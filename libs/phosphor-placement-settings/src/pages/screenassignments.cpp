// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "screenassignments.h"

#include "pages/settingscatalog.h"
#include "rules/rulelookups.h"
#include "services/stagingservice.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorProtocol/ScrollAxisEnum.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QScreen>

#include <optional>
#include <utility>

namespace PhosphorPlacementSettings {

namespace {

constexpr int MaxPreviewTabs = 64;
constexpr qint64 StripRefreshMinIntervalMs = 250;

int modeFromIpcString(const QString& mode)
{
    if (mode == PhosphorPlacementIpc::Mode::Tiling) {
        return static_cast<int>(PhosphorZones::AssignmentEntry::Autotile);
    }
    if (mode == PhosphorPlacementIpc::Mode::Scrolling) {
        return static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling);
    }
    return static_cast<int>(PhosphorZones::AssignmentEntry::Snapping);
}

QVariantList screenStatesFromIpc(const QJsonArray& array)
{
    const QList<PhosphorPlacementIpc::ScreenStateInfo> states =
        PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenStateInfo>(array);
    QVariantList result;
    result.reserve(states.size());
    for (const PhosphorPlacementIpc::ScreenStateInfo& state : states) {
        QVariantMap map;
        map.insert(QStringLiteral("screenId"), state.screen);
        map.insert(QStringLiteral("virtualDesktop"), state.desktop);
        map.insert(QStringLiteral("activity"), state.activity);
        // The pages show and change the assignment, also while the user turned the placement off there.
        map.insert(QStringLiteral("mode"), modeFromIpcString(state.assignedMode));
        map.insert(QStringLiteral("layoutsAvailable"), state.layoutsAvailable);
        map.insert(QStringLiteral("layoutId"), state.layoutId);
        map.insert(QStringLiteral("layoutName"), state.layoutName);
        map.insert(QStringLiteral("snappingLayoutId"), state.snappingLayoutId);
        map.insert(QStringLiteral("layoutIdExplicit"), state.layoutIdExplicit);
        map.insert(QStringLiteral("algorithmId"), state.algorithmId);
        map.insert(QStringLiteral("algorithmName"), state.algorithmName);
        map.insert(QStringLiteral("algorithmIdExplicit"), state.algorithmIdExplicit);
        map.insert(QStringLiteral("scrollingTemplateId"), state.scrollingTemplateId);
        map.insert(QStringLiteral("scrollingTemplateName"), state.scrollingTemplateName);
        map.insert(QStringLiteral("scrollingTemplateExplicit"), state.scrollingTemplateExplicit);
        map.insert(QStringLiteral("activeScrollingTemplateId"), state.activeScrollingTemplateId);
        if (state.tiledWindowCount.has_value()) {
            map.insert(QStringLiteral("tiledWindowCount"), *state.tiledWindowCount);
        }
        result.append(std::move(map));
    }
    return result;
}

} // namespace

bool stripVerticalForScreen(const Settings& settings, const QString& screenName)
{
    QVariantMap overrides = settings.getPerScreenScrollingSettings(screenName);
    if (overrides.isEmpty() && PhosphorIdentity::VirtualScreenId::isVirtual(screenName)) {
        overrides =
            settings.getPerScreenScrollingSettings(PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenName));
    }
    const QVariant axisOverride = overrides.value(QLatin1String(PerScreenScrollingKey::StripAxis));
    const int configured = axisOverride.isValid() ? axisOverride.toInt() : settings.scrollingStripAxis();

    if (configured == ConfigDefaults::scrollingStripAxisVertical())
        return true;
    if (configured == ConfigDefaults::scrollingStripAxisHorizontal())
        return false;

    QScreen* screen = PhosphorScreens::ScreenIdentity::findByIdOrName(screenName);
    if (!screen)
        return false;
    const QSize size = screen->geometry().size();
    return PhosphorProtocol::autoScrollAxisFor(size.width(), size.height()) == PhosphorProtocol::ScrollAxis::Vertical;
}

QString inUseKey(const QString& layoutId)
{
    QString key = layoutId;
    if (key.startsWith(QLatin1Char('{')) && key.endsWith(QLatin1Char('}'))) {
        key = key.mid(1, key.size() - 2);
    }
    return key.toLower();
}

QVariantMap layoutsInUse(const QVariantList& screenStates, int viewMode, const QVariantList& screens,
                         const std::function<bool(const QVariantMap& state)>& stateDisabled)
{
    QHash<QString, QStringList> labels;
    for (const QVariant& value : screenStates) {
        const QVariantMap state = value.toMap();
        if (state.value(QStringLiteral("mode")).toInt() != viewMode) {
            continue;
        }
        if (stateDisabled && stateDisabled(state)) {
            continue;
        }
        const QString screenId = state.value(QStringLiteral("screenId")).toString();
        QString running;
        if (viewMode == 0) {
            running = state.value(QStringLiteral("layoutId")).toString();
        } else if (viewMode == 1) {
            const QString algorithm = state.value(QStringLiteral("algorithmId")).toString();
            if (!algorithm.isEmpty() && algorithm != PhosphorZones::NoTilingAlgorithm) {
                running = QStringLiteral("autotile:") + algorithm;
            }
        } else if (viewMode == 2) {
            running = state.value(QStringLiteral("activeScrollingTemplateId")).toString();
        }
        if (!running.isEmpty()) {
            labels[inUseKey(running)].append(RuleLookups::screenLabel(screens, screenId));
        }
    }
    QVariantMap inUse;
    const QLocale locale;
    for (auto it = labels.constBegin(); it != labels.constEnd(); ++it) {
        inUse.insert(it.key(), locale.createSeparatedList(it.value()));
    }
    return inUse;
}

QVariantList stripPreviewFromRects(const QString& screenId, const QJsonArray& arr)
{
    QVariantList zones;
    zones.reserve(arr.size());
    int emitted = 0;
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isObject()) {
            continue;
        }
        ++emitted;
        const QJsonObject rect = arr.at(i).toObject();
        QVariantMap relGeo;
        relGeo[PhosphorZones::ZoneJsonKeys::X] = rect.value(PhosphorZones::ZoneJsonKeys::X).toDouble();
        relGeo[PhosphorZones::ZoneJsonKeys::Y] = rect.value(PhosphorZones::ZoneJsonKeys::Y).toDouble();
        relGeo[PhosphorZones::ZoneJsonKeys::Width] = rect.value(PhosphorZones::ZoneJsonKeys::Width).toDouble();
        relGeo[PhosphorZones::ZoneJsonKeys::Height] = rect.value(PhosphorZones::ZoneJsonKeys::Height).toDouble();
        QVariantMap zone;
        const int zoneNumber = rect.value(PhosphorZones::ZoneJsonKeys::ZoneNumber).toInt(emitted);
        zone[PhosphorZones::ZoneJsonKeys::ZoneNumber] = zoneNumber;
        zone[PhosphorZones::ZoneJsonKeys::RelativeGeometry] = relGeo;
        zone[PhosphorZones::ZoneJsonKeys::Id] = QStringLiteral("strip:%1:%2").arg(screenId).arg(zoneNumber);
        zone[PhosphorZones::ZoneJsonKeys::Name] = QString();
        zone[PhosphorZones::ZoneJsonKeys::UseCustomColors] = false;

        const int rawTabCount = rect.value(PhosphorProtocol::Service::StripPreviewKey::TabCount).toInt();
        const int tabCount = qMin(rawTabCount, MaxPreviewTabs);
        if (rawTabCount > MaxPreviewTabs) {
            qCWarning(lcCore) << "getScrollingStripPreview: capping tab count" << rawTabCount << "at" << MaxPreviewTabs
                              << "for screen" << screenId;
        }
        if (tabCount > 0) {
            zone[PhosphorProtocol::Service::StripPreviewKey::TabCount] = tabCount;
            const int rawActiveTab = rect.value(PhosphorProtocol::Service::StripPreviewKey::ActiveTab).toInt(0);
            const int activeTab = qBound(0, rawActiveTab, tabCount - 1);
            if (rawActiveTab != activeTab) {
                qCWarning(lcCore) << "getScrollingStripPreview: active tab" << rawActiveTab << "outside 0.."
                                  << (tabCount - 1) << "for screen" << screenId;
            }
            zone[PhosphorProtocol::Service::StripPreviewKey::ActiveTab] = activeTab;
            const int rawTabPosition = rect.value(PhosphorProtocol::Service::StripPreviewKey::TabPosition).toInt(0);
            const int tabPosition = qBound(0, rawTabPosition, 3);
            if (rawTabPosition != tabPosition) {
                qCWarning(lcCore) << "getScrollingStripPreview: tab position" << rawTabPosition
                                  << "outside 0..3 for screen" << screenId;
            }
            zone[PhosphorProtocol::Service::StripPreviewKey::TabPosition] = tabPosition;
            zone[PhosphorProtocol::Service::StripPreviewKey::TabLength] =
                rect.value(PhosphorProtocol::Service::StripPreviewKey::TabLength).toDouble(1.0);
        }
        zones.append(zone);
    }
    return zones;
}

bool stageableDesktop(int virtualDesktop, const DesktopState& desktops)
{
    if (virtualDesktop < 0) {
        return false;
    }
    return !(desktops.countFromDaemon && virtualDesktop > desktops.count);
}

ScreenAssignments::ScreenAssignments(const Settings& settings, StagingService& staging, const SettingsCatalog& catalog,
                                     std::function<bool()> daemonRunning, QObject* parent, PlacementIpcClient* ipc)
    : QObject(parent)
    , m_settings(settings)
    , m_staging(staging)
    , m_catalog(catalog)
    , m_daemonRunning(std::move(daemonRunning))
    , m_ipc(ipc)
{
    connect(&m_states, &ScreenStatesCache::refreshDue, this, &ScreenAssignments::refresh);
    connect(&m_states, &ScreenStatesCache::statesChanged, this, &ScreenAssignments::screenStatesChanged);
    const auto disableListChanged = [this] {
        ++m_disableListsRevision;
        Q_EMIT disableListsChanged();
    };
    connect(&m_settings, &ISettings::disabledMonitorsChanged, this, disableListChanged);
    connect(&m_settings, &ISettings::disabledDesktopsChanged, this, disableListChanged);
    connect(&m_settings, &ISettings::disabledActivitiesChanged, this, disableListChanged);
    connect(&m_catalog, &SettingsCatalog::desktopsRenumbered, this, [this](const PhosphorEngine::DesktopRemap& remap) {
        if (m_staging.renumberDesktops([&remap](int desktop) {
                return remap.map(desktop);
            })) {
            Q_EMIT stagingChanged();
        }
    });
    // When daemon availability transitions to running (after PlacementServiceWatcher
    // verifies placement.status()), refresh screen states and any cached strips.
    connect(this, &ScreenAssignments::daemonRunningChanged, this, [this] {
        if (!this->daemonRunning() || !m_ipc || !m_ipc->isConnected()) {
            return;
        }
        scheduleRefresh();
        const QStringList cachedScreens = m_stripCache.keys();
        for (const QString& screenId : cachedScreens) {
            requestStripRefresh(screenId, /*force=*/true);
        }
    });
}

ScreenAssignments::~ScreenAssignments()
{
    if (m_ipc) {
        for (const int sub : {m_assignmentsSub, m_desktopsSub, m_activitiesSub, m_tilesSub, m_stripSub}) {
            if (sub != 0) {
                m_ipc->unsubscribe(sub);
            }
        }
    }
}

int ScreenAssignments::disableListsRevision() const
{
    return m_disableListsRevision;
}

bool ScreenAssignments::daemonRunning() const
{
    return m_daemonRunning && m_daemonRunning();
}

QVariantList ScreenAssignments::screenStates() const
{
    return m_states.states();
}

void ScreenAssignments::subscribeToDaemon()
{
    if (!m_ipc || m_subscribed) {
        return;
    }
    m_subscribed = true;
    m_assignmentsSub =
        m_ipc->subscribe(PhosphorPlacementIpc::Target::Assignments, PhosphorPlacementIpc::Event::Changed);
    m_desktopsSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Desktops, PhosphorPlacementIpc::Event::Changed);
    m_activitiesSub =
        m_ipc->subscribe(PhosphorPlacementIpc::Target::Desktops, PhosphorPlacementIpc::Event::ActivitiesChanged);
    m_tilesSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Placement, PhosphorPlacementIpc::Event::TilesChanged);
    m_stripSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Strip, PhosphorPlacementIpc::Event::Changed);

    connect(m_ipc, &PlacementIpcClient::ready, this, [this] {
        if (!daemonRunning()) {
            return;
        }
        scheduleRefresh();
        const QStringList cachedScreens = m_stripCache.keys();
        for (const QString& screenId : cachedScreens) {
            requestStripRefresh(screenId, /*force=*/true);
        }
    });
    connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
        m_latestRefreshGen = m_states.beginRequest();
        QStringList cleared;
        for (auto it = m_stripCache.begin(); it != m_stripCache.end(); ++it) {
            ++it->generation;
            it->inFlight = false;
            it->loaded = false;
            if (!it->preview.isEmpty() || !it->blueprint.isEmpty()) {
                it->preview.clear();
                it->blueprint.clear();
                cleared.append(it.key());
            }
        }
        for (const QString& screenId : std::as_const(cleared)) {
            Q_EMIT scrollingStripChanged(screenId);
        }
    });
    connect(m_ipc, &PlacementIpcClient::eventReceived, this,
            [this](const QString& target, const QString& signalName, const QJsonArray& args) {
                if (target == PhosphorPlacementIpc::Target::Assignments
                    && signalName == PhosphorPlacementIpc::Event::Changed) {
                    Q_EMIT screenLayoutChanged();
                    scheduleRefresh();
                    return;
                }
                if (target == PhosphorPlacementIpc::Target::Desktops
                    && (signalName == PhosphorPlacementIpc::Event::Changed
                        || signalName == PhosphorPlacementIpc::Event::ActivitiesChanged)) {
                    scheduleRefresh();
                    return;
                }
                if (target == PhosphorPlacementIpc::Target::Placement
                    && signalName == PhosphorPlacementIpc::Event::TilesChanged) {
                    scheduleRefresh();
                    return;
                }
                if (target == PhosphorPlacementIpc::Target::Strip
                    && signalName == PhosphorPlacementIpc::Event::Changed) {
                    const QString screenId =
                        !args.isEmpty() ? args.at(0).toObject().value(QLatin1String("screen")).toString() : QString();
                    if (!screenId.isEmpty() && m_stripCache.contains(screenId)) {
                        requestStripRefresh(screenId, /*force=*/true);
                    }
                }
            });
}

QVariantList ScreenAssignments::readScreenStates()
{
    scheduleRefresh();
    return m_states.states();
}

void ScreenAssignments::scheduleRefresh()
{
    m_states.schedule();
}

void ScreenAssignments::refresh()
{
    if (!daemonRunning() || !m_ipc || !m_ipc->isConnected()) {
        return;
    }

    const quint64 request = m_states.beginRequest();
    m_latestRefreshGen = request;

    m_ipc->call(PhosphorPlacementIpc::Target::Assignments, QLatin1StringView("states"), {}, this,
                [this, request](const PhosphorIpc::IpcReply& reply) {
                    if (request != m_latestRefreshGen) {
                        return;
                    }
                    if (reply.isError() || !reply.result.isArray()) {
                        qCWarning(lcCore)
                            << "ScreenAssignments::refresh: assignments.states IPC call failed:" << reply.errorCode
                            << reply.errorMessage;
                        m_states.finishRequest(request, false, {});
                        return;
                    }
                    m_states.finishRequest(request, true, screenStatesFromIpc(reply.result.toArray()));
                });
}

void ScreenAssignments::requestStripRefresh(const QString& screenId, bool force)
{
    if (screenId.isEmpty() || !daemonRunning() || !m_ipc || !m_ipc->isConnected()) {
        return;
    }
    StripCacheEntry& entry = m_stripCache[screenId];
    if (!force) {
        if (entry.inFlight) {
            return;
        }
        if (entry.loaded && entry.lastFetched.isValid() && entry.lastFetched.elapsed() < StripRefreshMinIntervalMs) {
            return;
        }
    }

    entry.inFlight = true;
    const quint64 gen = ++entry.generation;
    m_ipc->call(PhosphorPlacementIpc::Target::Strip, QLatin1StringView("get"), {screenId}, this,
                [this, screenId, gen, force](const PhosphorIpc::IpcReply& reply) {
                    auto it = m_stripCache.find(screenId);
                    if (it == m_stripCache.end() || it->generation != gen) {
                        return;
                    }
                    it->inFlight = false;
                    it->lastFetched.start();

                    if (reply.isError() || !reply.result.isObject()) {
                        const bool hadData = !it->preview.isEmpty() || !it->blueprint.isEmpty();
                        it->preview.clear();
                        it->blueprint.clear();
                        it->loaded = true;
                        if (hadData || force) {
                            Q_EMIT scrollingStripChanged(screenId);
                        }
                        return;
                    }

                    const QJsonObject obj = reply.result.toObject();
                    QVariantList freshPreview =
                        stripPreviewFromRects(screenId, obj.value(QLatin1String("visible")).toArray());
                    const QJsonObject blueprintObj = obj.value(QLatin1String("blueprint")).toObject();
                    QVariantMap freshBlueprint = blueprintObj.isEmpty() ? QVariantMap() : blueprintObj.toVariantMap();

                    const bool changed = (freshPreview != it->preview || freshBlueprint != it->blueprint);
                    it->preview = std::move(freshPreview);
                    it->blueprint = std::move(freshBlueprint);
                    it->loaded = true;
                    if (changed || force) {
                        Q_EMIT scrollingStripChanged(screenId);
                    }
                });
}

QVariantMap ScreenAssignments::blueprintProgress(const QString& screenId)
{
    if (screenId.isEmpty()) {
        return {};
    }
    requestStripRefresh(screenId, /*force=*/false);
    return m_stripCache.value(screenId).blueprint;
}

QVariantMap ScreenAssignments::layoutsInUse(const QVariantList& screenStates, int viewMode,
                                            const QVariantList& screens) const
{
    if (viewMode < PhosphorZones::AssignmentEntry::Snapping || viewMode > PhosphorZones::AssignmentEntry::Scrolling) {
        return {};
    }
    const auto mode = static_cast<PhosphorZones::AssignmentEntry::Mode>(viewMode);
    return PhosphorPlacementSettings::layoutsInUse(
        screenStates, viewMode, screens, [this, mode](const QVariantMap& state) {
            return PhosphorEngineRuntime::isContextDisabled(&m_settings, mode,
                                                            state.value(QStringLiteral("screenId")).toString(),
                                                            state.value(QStringLiteral("virtualDesktop")).toInt(),
                                                            state.value(QStringLiteral("activity")).toString());
        });
}

QString ScreenAssignments::inUseKey(const QString& layoutId) const
{
    return PhosphorPlacementSettings::inUseKey(layoutId);
}

QVariantList ScreenAssignments::stripPreview(const QString& screenId)
{
    if (screenId.isEmpty()) {
        return {};
    }
    requestStripRefresh(screenId, /*force=*/false);
    return m_stripCache.value(screenId).preview;
}

bool ScreenAssignments::stripVertical(const QString& screenName) const
{
    return stripVerticalForScreen(m_settings, screenName);
}

QVariantMap ScreenAssignments::stagedAssignment(const QString& screenName, int virtualDesktop,
                                                const QString& activityId) const
{
    auto* s = m_staging.stagedAssignmentFor(screenName, virtualDesktop, activityId);
    if (!s)
        return {};
    QVariantMap map;
    if (s->snappingLayoutId.has_value())
        map[QStringLiteral("layoutId")] = *s->snappingLayoutId;
    if (s->tilingAlgorithmId.has_value()) {
        const QString& val = *s->tilingAlgorithmId;
        map[QStringLiteral("algorithmId")] =
            PhosphorLayout::LayoutId::isAutotile(val) ? PhosphorLayout::LayoutId::extractAlgorithmId(val) : val;
    }
    if (s->scrollingTemplateId.has_value())
        map[QStringLiteral("scrollingTemplateId")] = *s->scrollingTemplateId;
    if (s->stagedMode.has_value()) {
        map[QStringLiteral("mode")] = *s->stagedMode;
    }
    return map;
}

void ScreenAssignments::stageEntry(const QString& screenName, int virtualDesktop, const QString& activityId, int mode,
                                   const QString& snappingLayoutId, const QString& tilingAlgorithmId)
{
    if (mode < static_cast<int>(PhosphorZones::AssignmentEntry::Snapping)
        || mode > static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling)) {
        qCWarning(lcCore) << "stageAssignmentEntry: refusing unknown mode" << mode << "for screen" << screenName;
        return;
    }
    const DesktopState desktops = m_catalog.desktops();
    if (!stageableDesktop(virtualDesktop, desktops)) {
        qCWarning(lcCore) << "stageAssignmentEntry: refusing virtual desktop" << virtualDesktop << "outside 0.."
                          << desktops.count << "for screen" << screenName;
        return;
    }
    m_staging.stageAssignmentEntry(screenName, virtualDesktop, activityId, mode, snappingLayoutId, tilingAlgorithmId);
    Q_EMIT edited();
}

void ScreenAssignments::stageTemplate(const QString& screenName, int virtualDesktop, const QString& activityId,
                                      const QString& templateId)
{
    const DesktopState desktops = m_catalog.desktops();
    if (!stageableDesktop(virtualDesktop, desktops)) {
        qCWarning(lcCore) << "stageScrollingTemplate: refusing virtual desktop" << virtualDesktop << "outside 0.."
                          << desktops.count << "for screen" << screenName;
        return;
    }
    m_staging.stageScrollingTemplate(screenName, virtualDesktop, activityId, templateId);
    Q_EMIT edited();
}

} // namespace PhosphorPlacementSettings
