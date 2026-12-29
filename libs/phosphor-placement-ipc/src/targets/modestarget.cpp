// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "modestarget.h"

#include "placementreads.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorEngine/PlacementModePluginLoader.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QJsonArray>
#include <QJsonValue>
#include <QLatin1StringView>
#include <QSet>

#include <algorithm>
#include <utility>

namespace PhosphorPlacementIpc {

namespace {

namespace ModesKey {
constexpr QLatin1StringView ActionId("actionId");
constexpr QLatin1StringView Active("active");
constexpr QLatin1StringView ActiveModeId("activeModeId");
constexpr QLatin1StringView ActiveScreens("activeScreens");
constexpr QLatin1StringView Activity("activity");
constexpr QLatin1StringView DefaultEnabled("defaultEnabled");
constexpr QLatin1StringView Description("description");
constexpr QLatin1StringView Desktop("desktop");
constexpr QLatin1StringView DragModel("dragModel");
constexpr QLatin1StringView Enabled("enabled");
constexpr QLatin1StringView Error("error");
constexpr QLatin1StringView FallbackEligible("fallbackEligible");
constexpr QLatin1StringView FallbackModeId("fallbackModeId");
constexpr QLatin1StringView FilePath("filePath");
constexpr QLatin1StringView Handled("handled");
constexpr QLatin1StringView HostCapabilities("hostCapabilities");
constexpr QLatin1StringView Icon("icon");
constexpr QLatin1StringView Id("id");
constexpr QLatin1StringView IsNone("isNone");
constexpr QLatin1StringView LayoutIdPrefix("layoutIdPrefix");
constexpr QLatin1StringView LayoutSupport("layoutSupport");
constexpr QLatin1StringView Message("message");
constexpr QLatin1StringView Metadata("metadata");
constexpr QLatin1StringView ModeId("modeId");
constexpr QLatin1StringView Modes("modes");
constexpr QLatin1StringView Name("name");
constexpr QLatin1StringView Order("order");
constexpr QLatin1StringView OverviewActions("overviewActions");
constexpr QLatin1StringView Presets("presets");
constexpr QLatin1StringView Reason("reason");
constexpr QLatin1StringView RejectedPlugins("rejectedPlugins");
constexpr QLatin1StringView Result("result");
constexpr QLatin1StringView Revision("revision");
constexpr QLatin1StringView Screen("screen");
constexpr QLatin1StringView ScreenId("screenId");
constexpr QLatin1StringView SessionOnly("sessionOnly");
constexpr QLatin1StringView SettingsModuleId("settingsModuleId");
constexpr QLatin1StringView ShortcutScope("shortcutScope");
constexpr QLatin1StringView State("state");
} // namespace ModesKey

QJsonArray presetsToJson(const QList<PhosphorEngine::PlacementModePreset>& presets)
{
    QJsonArray array;
    for (const PhosphorEngine::PlacementModePreset& preset : presets) {
        array.append(QJsonObject{{ModesKey::Id, preset.id},
                                 {ModesKey::Name, preset.name},
                                 {ModesKey::Description, preset.description},
                                 {ModesKey::Icon, preset.icon},
                                 {ModesKey::IsNone, preset.isNone},
                                 {ModesKey::Metadata, PhosphorIpc::variantToJson(preset.metadata).toObject()}});
    }
    return array;
}

} // namespace

ModesTarget::ModesTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
{
    m_knownModes = buildModesList();
    m_knownStates = captureAllStates();

    const auto markBoth = [this] {
        m_modesStale = true;
        m_statesStale = true;
        startTimer();
    };
    const auto markStates = [this] {
        m_statesStale = true;
        startTimer();
    };

    if (PhosphorEngine::PlacementModeRegistry* const registry = engine()->modeRegistry()) {
        watch(registry, &PhosphorEngine::PlacementModeRegistry::registryChanged, markBoth);
        watch(registry, &PhosphorEngine::PlacementModeRegistry::engineDestroyed, markBoth);
        watch(registry, &PhosphorEngine::PlacementModeRegistry::engineInstantiated, [this](const QString& modeId) {
            if (engine() && engine()->modeRegistry()) {
                watchEngine(engine()->modeRegistry()->engine(modeId));
            }
            m_modesStale = true;
            m_statesStale = true;
            startTimer();
        });
        for (PhosphorEngine::PlacementEngineBase* const eng : registry->engines()) {
            watchEngine(eng);
        }
    }

    if (PhosphorEngineRuntime::Settings* const settings = engine()->settings()) {
        watch(settings, &PhosphorEngineRuntime::Settings::settingsChanged, markBoth);
        watch(settings, &PhosphorEngineRuntime::Settings::systemColorSchemeChanged, markBoth);
    }
    if (PhosphorEngineRuntime::RuleService* const rules = engine()->ruleService()) {
        watch(rules, &PhosphorEngineRuntime::RuleService::rulesChanged, markBoth);
    }
    if (PhosphorEngineRuntime::LayoutService* const layouts = engine()->layoutService()) {
        watch(layouts, &PhosphorEngineRuntime::LayoutService::screenStatesChanged, markBoth);
        watch(layouts, &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied, markBoth);
        watch(layouts, &PhosphorEngineRuntime::LayoutService::layoutListChanged, markStates);
        watch(layouts, &PhosphorEngineRuntime::LayoutService::scrollingTemplatesChanged, markStates);
    }
    if (PhosphorZones::LayoutRegistry* const layoutManager = engine()->layoutManager()) {
        watch(layoutManager, &PhosphorZones::LayoutRegistry::layoutAssigned, markBoth);
    }
    if (PhosphorEngineRuntime::TilingService* const tiling = engine()->tilingService()) {
        watch(tiling, &PhosphorEngineRuntime::TilingService::enabledChanged, markBoth);
        watch(tiling, &PhosphorEngineRuntime::TilingService::managedScreensChanged, markBoth);
        watch(tiling, &PhosphorEngineRuntime::TilingService::tilingChanged, markStates);
    }
    if (PhosphorEngineRuntime::ScrollingService* const scrolling = engine()->scrollingService()) {
        watch(scrolling, &PhosphorEngineRuntime::ScrollingService::scrollingScreensChanged, markBoth);
        watch(scrolling, &PhosphorEngineRuntime::ScrollingService::stripChanged, markStates);
    }
    if (PhosphorScreens::ScreenManager* const screens = engine()->screenManager()) {
        watch(screens, &PhosphorScreens::ScreenManager::screenAdded, markBoth);
        watch(screens, &PhosphorScreens::ScreenManager::screenRemoved, markBoth);
        watch(screens, &PhosphorScreens::ScreenManager::virtualScreensChanged, markBoth);
        watch(screens, &PhosphorScreens::ScreenManager::screenIdentifierChanged, markBoth);
        watch(screens, &PhosphorScreens::ScreenManager::screenGeometryChanged, markBoth);
        watch(screens, &PhosphorScreens::ScreenManager::virtualScreenRegionsChanged, markBoth);
        watch(screens, &PhosphorScreens::ScreenManager::acceptedPixelSizeChanged, markBoth);
    }
    if (PhosphorWorkspaces::VirtualDesktopManager* const desktops = engine()->virtualDesktopManager()) {
        watch(desktops, &PhosphorWorkspaces::VirtualDesktopManager::desktopsChanged, markBoth);
        watch(desktops, &PhosphorWorkspaces::VirtualDesktopManager::desktopCountChanged, markBoth);
        watch(desktops, &PhosphorWorkspaces::VirtualDesktopManager::currentDesktopChanged, markBoth);
        watch(desktops, &PhosphorWorkspaces::VirtualDesktopManager::screenDesktopChanged, markBoth);
        watch(desktops, &PhosphorWorkspaces::VirtualDesktopManager::screenDesktopSeeded, markBoth);
    }
    if (PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager()) {
        watch(activities, &PhosphorWorkspaces::ActivityManager::currentActivityChanged, markBoth);
    }
    if (PhosphorEngineRuntime::WindowTracker* const tracker = engine()->windowTracker()) {
        watch(tracker, &PhosphorEngineRuntime::WindowTracker::windowFloatingChanged, markStates);
        watch(tracker, &PhosphorEngineRuntime::WindowTracker::windowZoneChanged, markStates);
    }
}

void ModesTarget::watchEngine(PhosphorEngine::PlacementEngineBase* eng)
{
    if (!eng) {
        return;
    }
    const auto markStates = [this] {
        m_statesStale = true;
        startTimer();
    };
    watch(eng, &PhosphorEngine::PlacementEngineBase::placementChanged, markStates);
    watch(eng, &PhosphorEngine::PlacementEngineBase::algorithmChanged, markStates);
    watch(eng, &PhosphorEngine::PlacementEngineBase::windowFloatingChanged, markStates);
    watch(eng, &PhosphorEngine::PlacementEngineBase::windowsReleased, markStates);
}

QStringList ModesTarget::advertisedHostCapabilities() const
{
    QStringList caps;
    if (!engine()) {
        return caps;
    }
    QSet<QString> seen;
    for (const QString& cap : engine()->hostCapabilities()) {
        if (!cap.isEmpty() && !seen.contains(cap)) {
            seen.insert(cap);
            caps.append(cap);
        }
    }
    return caps;
}

QJsonObject ModesTarget::buildModesList() const
{
    QJsonArray modesArray;
    QString fallbackModeId;
    if (engine() && engine()->modeRegistry()) {
        const PhosphorEngine::PlacementModeRegistry* const registry = engine()->modeRegistry();
        fallbackModeId = registry->fallbackModeId();
        const QHash<QString, QStringList> screensByMode = groupScreensByActiveMode(readActiveModesByScreen(*engine()));
        const QList<PhosphorEngine::PlacementModeDescriptor> descriptors = registry->descriptors();
        for (const PhosphorEngine::PlacementModeDescriptor& desc : descriptors) {
            modesArray.append(QJsonObject{
                {ModesKey::Id, desc.id},
                {ModesKey::Name, desc.name},
                {ModesKey::Description, desc.description},
                {ModesKey::Icon, desc.icon},
                {ModesKey::Order, desc.order},
                {ModesKey::LayoutIdPrefix, desc.layoutIdPrefix},
                {ModesKey::LayoutSupport, layoutSupportWireName(desc.layoutSupport)},
                {ModesKey::DragModel, dragModelWireName(desc.dragModel)},
                {ModesKey::ShortcutScope, desc.shortcutScope},
                {ModesKey::OverviewActions, listToJson(readOverviewActions(desc.overviewActions))},
                {ModesKey::DefaultEnabled, desc.defaultEnabled},
                {ModesKey::FallbackEligible, desc.fallbackEligible},
                {ModesKey::Enabled, engine()->modeEnabledById(desc.id)},
                {ModesKey::ActiveScreens, QJsonArray::fromStringList(screensByMode.value(desc.id))},
                {ModesKey::SettingsModuleId, desc.settingsModuleId},
            });
        }
    }

    QJsonArray rejectedArray;
    if (engine()) {
        for (const PhosphorEngine::RejectedModePlugin& rejected : engine()->rejectedModePlugins()) {
            rejectedArray.append(QJsonObject{
                {ModesKey::FilePath, rejected.filePath},
                {ModesKey::Id, rejected.id},
                {ModesKey::Reason, rejected.reason},
            });
        }
    }

    return QJsonObject{
        {ModesKey::Modes, modesArray},
        {ModesKey::FallbackModeId, fallbackModeId},
        {ModesKey::HostCapabilities, QJsonArray::fromStringList(advertisedHostCapabilities())},
        {ModesKey::RejectedPlugins, rejectedArray},
    };
}

QJsonObject ModesTarget::buildScreenState(const QString& screenId, const QString& requestedModeId) const
{
    const PhosphorEngine::PlacementModeRegistry* const registry = engine() ? engine()->modeRegistry() : nullptr;
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine() ? engine()->screenModeRouter() : nullptr;
    const QString activeModeId = router ? router->modeIdFor(screenId) : QString();
    const QString targetModeId = requestedModeId.isEmpty() ? activeModeId : requestedModeId;

    const auto modelessState = [&screenId]() {
        return QJsonObject{
            {ModesKey::ModeId, QString()},
            {ModesKey::Screen, screenId},
            {ModesKey::Active, false},
            {ModesKey::Enabled, false},
            {ModesKey::State, QJsonObject{}},
            {ModesKey::Presets, QJsonArray{}},
            {ModesKey::OverviewActions, QJsonArray{}},
        };
    };

    if (targetModeId.isEmpty() || !registry) {
        return modelessState();
    }

    const PhosphorEngine::PlacementEngineBase* const eng = registry->engine(targetModeId);
    const std::optional<PhosphorEngine::PlacementModeDescriptor> desc = registry->descriptor(targetModeId);
    if (!eng || !desc) {
        return modelessState();
    }

    const QVariantMap stateMap = eng->queryModeState(screenId);
    const QList<PhosphorEngine::PlacementModePreset> presets = eng->availablePresets(screenId);
    return QJsonObject{
        {ModesKey::ModeId, targetModeId},
        {ModesKey::Screen, screenId},
        {ModesKey::Active, activeModeId == targetModeId && eng->isActiveOnScreen(screenId)},
        {ModesKey::Enabled, engine()->modeEnabledById(targetModeId)},
        {ModesKey::State, PhosphorIpc::variantToJson(stateMap).toObject()},
        {ModesKey::Presets, presetsToJson(presets)},
        {ModesKey::OverviewActions, listToJson(readOverviewActions(desc->overviewActions))},
    };
}

QHash<QString, QJsonObject> ModesTarget::captureAllStates() const
{
    QHash<QString, QJsonObject> states;
    if (!engine() || !engine()->screenManager()) {
        return states;
    }
    for (const QString& screenId : engine()->screenManager()->effectiveScreenIds()) {
        states.insert(screenId, buildScreenState(screenId, QString()));
    }
    return states;
}

QJsonObject ModesTarget::list()
{
    refreshModes();
    if (!isReduced()) {
        return m_knownModes;
    }
    QJsonObject reduced = m_knownModes;
    reduced.remove(ModesKey::RejectedPlugins);
    return reduced;
}

QJsonObject ModesTarget::state(const QString& screen, const QString& modeId)
{
    refreshStates();
    const std::optional<QString> screenId = screenArgument(screen);
    if (!screenId) {
        return {};
    }
    if (!modeId.isEmpty()) {
        if (!PhosphorLayout::ModeId::isValid(modeId)) {
            return failArgument(QString(ModesKey::ModeId), QStringLiteral("invalid mode ID '%1'").arg(modeId));
        }
        const PhosphorEngine::PlacementModeRegistry* const registry = engine()->modeRegistry();
        if (!registry || !registry->engine(modeId)) {
            return fail(Error::ModeUnavailable.data(), QStringLiteral("mode '%1' is not loaded").arg(modeId));
        }
    }
    return buildScreenState(*screenId, modeId);
}

QJsonObject ModesTarget::invoke(const QString& actionId, const QJsonObject& params, const QString& modeId,
                                const QString& screen)
{
    if (actionId.isEmpty()) {
        return failArgument(QString(ModesKey::ActionId), QStringLiteral("actionId must not be empty"));
    }

    QString resolvedScreen;
    if (!screen.isEmpty()) {
        const std::optional<QString> validated = screenArgument(screen);
        if (!validated) {
            return {};
        }
        resolvedScreen = *validated;
    } else if (engine()) {
        resolvedScreen = engine()->focusedScreenId();
    }

    if (params.contains(ModesKey::ScreenId)) {
        const QJsonValue paramScreenValue = params.value(ModesKey::ScreenId);
        if (!paramScreenValue.isString()) {
            return failArgument(QStringLiteral("params"), QStringLiteral("'screenId' must be a string"), -1,
                                QString(ModesKey::ScreenId));
        }
        const QString paramScreen = paramScreenValue.toString();
        if (!paramScreen.isEmpty() && paramScreen != resolvedScreen) {
            return failArgument(QStringLiteral("params"), QStringLiteral("'screenId' does not match target screen"), -1,
                                QString(ModesKey::ScreenId));
        }
    }

    const PhosphorEngine::PlacementModeRegistry* const registry = engine() ? engine()->modeRegistry() : nullptr;
    QString targetModeId = modeId;
    if (!targetModeId.isEmpty()) {
        if (!PhosphorLayout::ModeId::isValid(targetModeId)) {
            return failArgument(QString(ModesKey::ModeId), QStringLiteral("invalid mode ID '%1'").arg(targetModeId));
        }
    } else {
        if (resolvedScreen.isEmpty()) {
            return fail(PhosphorIpc::ErrorCode::NoScreen, QStringLiteral("no focused screen for mode action"));
        }
        const PhosphorEngineRuntime::ScreenModeRouter* const router = engine()->screenModeRouter();
        targetModeId = router ? router->modeIdFor(resolvedScreen) : QString();
    }

    PhosphorEngine::PlacementEngineBase* const eng =
        (!targetModeId.isEmpty() && registry) ? registry->engine(targetModeId) : nullptr;
    if (!eng) {
        return fail(Error::ModeUnavailable.data(),
                    targetModeId.isEmpty()
                        ? QStringLiteral("no active placement mode on screen '%1'").arg(resolvedScreen)
                        : QStringLiteral("mode '%1' is not loaded").arg(targetModeId));
    }
    if (!eng->isMasterEnabled()) {
        return fail(Error::ModeUnavailable.data(), QStringLiteral("mode '%1' is disabled").arg(targetModeId));
    }

    if (!resolvedScreen.isEmpty()) {
        if (const PhosphorContext::ContextResolver* const contexts = engine()->contextResolver()) {
            const PhosphorContext::ContextHandle ctx = contexts->handleForModeId(resolvedScreen, targetModeId);
            if (contexts->isDisabled(ctx)) {
                return fail(Refusal{
                    .code = QString(Error::Refused),
                    .message = QStringLiteral("placement is disabled for screen '%1'").arg(resolvedScreen),
                    .reason = QStringLiteral("context_disabled"),
                });
            }
            if (contexts->isLocked(ctx)) {
                return fail(Refusal{
                    .code = QString(Error::Refused),
                    .message = QStringLiteral("the context on screen '%1' is locked").arg(resolvedScreen),
                    .reason = QStringLiteral("locked"),
                });
            }
        }
        const PhosphorEngineRuntime::ScreenModeRouter* const router = engine()->screenModeRouter();
        if ((router && router->modeIdFor(resolvedScreen) != targetModeId) || !eng->isActiveOnScreen(resolvedScreen)) {
            return fail(Error::WrongMode.data(),
                        QStringLiteral("mode '%1' is not active on screen '%2'").arg(targetModeId, resolvedScreen));
        }
    }

    QVariantMap callParams = params.toVariantMap();
    if (!resolvedScreen.isEmpty()) {
        callParams.insert(QString(ModesKey::ScreenId), resolvedScreen);
    } else {
        callParams.remove(QString(ModesKey::ScreenId));
    }

    const QVariantMap rawResult = eng->invokeModeAction(actionId, callParams);
    if (!rawResult.value(QString(ModesKey::Handled)).toBool()) {
        const QString err = rawResult.value(QString(ModesKey::Error)).toString();
        const QString reason = rawResult.value(QString(ModesKey::Reason)).toString();
        const QString rawMessage = rawResult.value(QString(ModesKey::Message)).toString();
        const auto errorText = [&](const QString& fallback) {
            if (!rawMessage.isEmpty()) {
                return rawMessage;
            }
            return reason.isEmpty() ? fallback : reason;
        };

        if (err == QLatin1StringView(PhosphorIpc::ErrorCode::InvalidArg)
            || reason == QLatin1StringView("invalid_argument")) {
            QJsonObject detail{{QLatin1String(PhosphorIpc::ErrorDetail::Argument), QStringLiteral("params")}};
            if (!reason.isEmpty()) {
                detail.insert(Error::Reason, reason);
            }
            return fail(PhosphorIpc::ErrorCode::InvalidArg,
                        errorText(QStringLiteral("invalid parameters for action '%1'").arg(actionId)), detail);
        }
        if (err == Error::Refused) {
            return fail(Refusal{
                .code = QString(Error::Refused),
                .message = errorText(QStringLiteral("mode '%1' refused action '%2'").arg(targetModeId, actionId)),
                .reason = reason,
            });
        }
        if (err == QLatin1StringView(PhosphorIpc::ErrorCode::NoWindow)) {
            return fail(Refusal{
                .code = QString::fromLatin1(PhosphorIpc::ErrorCode::NoWindow),
                .message = errorText(QStringLiteral("no window for action '%1'").arg(actionId)),
                .reason = reason,
            });
        }
        if (err == Error::WrongMode) {
            return fail(Refusal{
                .code = QString(Error::WrongMode),
                .message = errorText(QStringLiteral("mode '%1' cannot run action '%2'").arg(targetModeId, actionId)),
                .reason = reason,
            });
        }
        if (err == Error::ModeUnavailable) {
            return fail(Refusal{
                .code = QString(Error::ModeUnavailable),
                .message = errorText(QStringLiteral("mode '%1' is unavailable").arg(targetModeId)),
                .reason = reason,
            });
        }
        return fail(Refusal{
            .code = QString::fromLatin1(PhosphorIpc::ErrorCode::NotSupported),
            .message = errorText(QStringLiteral("mode '%1' does not support action '%2'").arg(targetModeId, actionId)),
            .reason = reason,
        });
    }

    m_statesStale = true;
    startTimer();
    return QJsonObject{
        {ModesKey::ModeId, targetModeId},
        {ModesKey::ActionId, actionId},
        {ModesKey::Screen, resolvedScreen},
        {ModesKey::Handled, true},
        {ModesKey::Result, PhosphorIpc::variantToJson(rawResult).toObject()},
    };
}

QJsonObject ModesTarget::setScreenMode(const QString& screen, const QString& modeId, int desktop,
                                       const QString& activity, bool sessionOnly)
{
    const std::optional<QString> screenId = screenArgument(screen);
    if (!screenId) {
        return {};
    }
    if (!PhosphorLayout::ModeId::isValid(modeId)) {
        return failArgument(QString(ModesKey::ModeId), QStringLiteral("invalid mode ID '%1'").arg(modeId));
    }
    if (!engine() || !engine()->layoutManager() || !engine()->layoutService() || !engine()->ruleService()) {
        return fail(PhosphorIpc::ErrorCode::Unavailable,
                    QStringLiteral("placement assignment services are unavailable"));
    }

    const PhosphorWorkspaces::VirtualDesktopManager* const desktops = engine()->virtualDesktopManager();
    const int maxDesktop = desktops ? std::max(1, desktops->desktopCount()) : 1;
    if (desktop < 0 || desktop > maxDesktop) {
        return failArgument(QString(ModesKey::Desktop), QStringLiteral("no desktop %1").arg(desktop));
    }
    const PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager();
    if (!activity.isEmpty() && !(activities && activities->activities().contains(activity))) {
        return failArgument(QString(ModesKey::Activity), QStringLiteral("no activity '%1'").arg(activity));
    }

    const PhosphorEngine::PlacementModeRegistry* const registry = engine()->modeRegistry();
    PhosphorEngine::PlacementEngineBase* const eng = registry ? registry->engine(modeId) : nullptr;
    if (!eng) {
        return fail(Error::ModeUnavailable.data(), QStringLiteral("mode '%1' is not loaded").arg(modeId));
    }
    if (!eng->isMasterEnabled()) {
        return fail(Error::ModeUnavailable.data(), QStringLiteral("mode '%1' is disabled").arg(modeId));
    }

    PhosphorZones::LayoutRegistry* const layouts = engine()->layoutManager();
    if (!sessionOnly) {
        layouts->rereadRulesAfterFailure();
    }

    const int visibleDesktop = currentDesktop(*engine(), *screenId);
    const int targetDesktop = desktop == 0 ? visibleDesktop : desktop;
    const QString visibleActivity = PhosphorWorkspaces::ActivityManager::currentActivityOrEmpty(activities);
    const QString resolvedActivity = activity.isEmpty() ? visibleActivity : activity;
    if (const PhosphorContext::ContextResolver* const contexts = engine()->contextResolver()) {
        PhosphorContext::ContextHandle lockCtx =
            contexts->handleForPersisted(*screenId, targetDesktop, resolvedActivity);
        if (targetDesktop != visibleDesktop || resolvedActivity != visibleActivity) {
            const QString targetModeId =
                layouts->assignmentEntryForScreen(*screenId, targetDesktop, resolvedActivity).effectiveModeId();
            if (!targetModeId.isEmpty()) {
                lockCtx.setModeId(targetModeId);
            }
        }
        if (contexts->isLocked(lockCtx)) {
            return fail(Refusal{
                .code = QString(Error::Refused),
                .message = QStringLiteral("the context on screen '%1' is locked").arg(*screenId),
                .reason = QStringLiteral("locked"),
            });
        }
    }

    PhosphorZones::LayoutRegistry::AssignmentUpdate update;
    update.screenId = *screenId;
    update.virtualDesktop = targetDesktop;
    update.activity = activity;
    if (sessionOnly) {
        const auto& session = layouts->sessionAssignments();
        const auto it = session.constFind({*screenId, targetDesktop, activity});
        update.entry =
            it != session.cend() ? it.value() : layouts->exactContextEntry(*screenId, targetDesktop, activity);
    } else {
        update.entry = layouts->exactContextEntry(*screenId, targetDesktop, activity);
    }
    update.entry.setModeId(modeId);

    if (!engine()->layoutService()->applyAssignmentUpdates({update}, sessionOnly)) {
        return fail(PhosphorIpc::ErrorCode::WriteFailed,
                    notWritten(engine()->ruleService()->fileInUse(), QStringLiteral("the rules were not written")));
    }

    refreshModes();
    refreshStates();
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine()->screenModeRouter();
    const QString activeModeId = router ? router->modeIdFor(*screenId) : QString();
    return QJsonObject{
        {ModesKey::Screen, *screenId}, {ModesKey::Desktop, targetDesktop},     {ModesKey::Activity, update.activity},
        {ModesKey::ModeId, modeId},    {ModesKey::ActiveModeId, activeModeId}, {ModesKey::SessionOnly, sessionOnly},
    };
}

void ModesTarget::refresh()
{
    refreshModes();
    refreshStates();
}

void ModesTarget::refreshAwaited()
{
    if (!engine()) {
        return;
    }
    if (m_modesStale && hasSubscribers(Event::Changed)) {
        refreshModes();
    }
    if (m_statesStale && hasSubscribers(Event::StateChanged)) {
        refreshStates();
    }
}

void ModesTarget::refreshModes()
{
    if (!engine()) {
        return;
    }
    m_modesStale = false;
    logRead("modes");
    const QJsonObject now = buildModesList();
    if (now != m_knownModes) {
        m_knownModes = now;
        Q_EMIT changed({{ModesKey::Revision, ++m_modesRevision}});
    }
}

void ModesTarget::refreshStates()
{
    if (!engine()) {
        return;
    }
    m_statesStale = false;
    logRead("mode states");
    const QHash<QString, QJsonObject> before = std::exchange(m_knownStates, captureAllStates());
    QStringList changedScreens;
    for (auto it = m_knownStates.cbegin(); it != m_knownStates.cend(); ++it) {
        if (before.value(it.key()) != it.value()) {
            changedScreens.append(it.key());
        }
    }
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        if (!m_knownStates.contains(it.key())) {
            changedScreens.append(it.key());
        }
    }
    std::sort(changedScreens.begin(), changedScreens.end());
    for (const QString& screenId : std::as_const(changedScreens)) {
        const QString modeId = m_knownStates.value(screenId).value(ModesKey::ModeId).toString();
        Q_EMIT stateChanged({{ModesKey::Screen, screenId}, {ModesKey::ModeId, modeId}});
    }
}

QList<PhosphorIpc::IpcFunctionInfo> ModesTarget::functionInfo()
{
    using namespace PhosphorIpc;
    const auto field = [](const char* name, const char* type, const char* description) {
        return IpcResultField{.name = QString::fromLatin1(name),
                              .description = QString::fromLatin1(description),
                              .type = QString::fromLatin1(type)};
    };
    const IpcErrorInfo invalidArg{QString::fromLatin1(ErrorCode::InvalidArg),
                                  QStringLiteral("An argument is invalid. The detail names the argument.")};
    const IpcErrorInfo unavailable{QString(Error::ModeUnavailable),
                                   QStringLiteral("The requested placement mode is not loaded or is disabled.")};
    const IpcErrorInfo refused{QString(Error::Refused),
                               QStringLiteral("The engine refuses the action. The detail holds `reason` when set.")};
    const IpcErrorInfo wrongMode{QString(Error::WrongMode),
                                 QStringLiteral("The target placement mode is not active on the screen.")};
    const IpcErrorInfo noWindow{QString::fromLatin1(ErrorCode::NoWindow),
                                QStringLiteral("No target window exists for the action.")};
    const IpcErrorInfo serviceUnavailable{QString::fromLatin1(ErrorCode::Unavailable),
                                          QStringLiteral("Required placement assignment services are unavailable.")};
    const IpcErrorInfo notSupported{QString::fromLatin1(ErrorCode::NotSupported),
                                    QStringLiteral("The target placement mode does not handle the action.")};
    const IpcErrorInfo writeFailed{QString::fromLatin1(ErrorCode::WriteFailed),
                                   QStringLiteral("The assignment file could not be written.")};

    return {
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Reduced,
         .description = QStringLiteral(
             "Loaded placement mode descriptors, fallback mode ID, advertised host capabilities, and rejected plugin "
             "diagnostics."),
         .result = {.description = QStringLiteral("Loaded placement modes and host discovery diagnostics."),
                    .fields = {field("modes", "array", "Loaded placement mode descriptors ordered by (order, id)."),
                               field("fallbackModeId", "string",
                                     "Canonical ID of the fallback mode, or empty when none."),
                               field("hostCapabilities", "array", "Host capabilities advertised to mode plugins."),
                               {.name = QStringLiteral("rejectedPlugins"),
                                .description = QStringLiteral(
                                    "Diagnostics for skipped plugin files. The host omits this field while locked."),
                                .type = QStringLiteral("array"),
                                .isPrivate = true}}}},
        {.name = QStringLiteral("state"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("Runtime state, presets, and overview actions of a placement mode on a screen."),
         .arguments = {{.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The screen ID. Empty uses the focused screen.")},
                       {.name = QStringLiteral("modeId"),
                        .description = QStringLiteral("Canonical mode ID. Empty uses the screen's active mode.")}},
         .result = {.description = QStringLiteral("Mode state snapshot for the screen."),
                    .fields = {field("modeId", "string", "Canonical mode ID, or empty when modeless."),
                               field("screen", "string", "Resolved effective screen ID."),
                               field("active", "boolean", "Whether this mode currently owns the screen."),
                               field("enabled", "boolean", "Whether this mode's global switch is on."),
                               field("state", "object", "Structured engine state from queryModeState()."),
                               field("presets", "array", "Available presets for the screen."),
                               field("overviewActions", "array", "Overview actions declared by the mode.")}},
         .errors = {noScreenInfo(), invalidArg, unavailable}},
        {.name = QStringLiteral("invoke"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Invoke a named action on a placement mode engine."),
         .arguments = {{.name = QStringLiteral("actionId"),
                        .description = QStringLiteral("The mode action identifier to invoke.")},
                       {.name = QStringLiteral("params"),
                        .description = QStringLiteral("Optional JSON object of action parameters.")},
                       {.name = QStringLiteral("modeId"),
                        .description = QStringLiteral("Canonical mode ID. Empty uses the screen's active mode.")},
                       {.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The screen ID. Empty uses the focused screen.")}},
         .result = {.description = QStringLiteral("Structured action result."),
                    .fields = {field("modeId", "string", "Canonical mode ID that handled the action."),
                               field("actionId", "string", "Invoked action identifier."),
                               field("screen", "string", "Resolved effective screen ID, or empty."),
                               field("handled", "boolean", "True when the mode engine handled the action."),
                               field("result", "object", "Raw result payload returned by invokeModeAction().")}},
         .errors = {noScreenInfo(), invalidArg, unavailable, refused, wrongMode, noWindow, notSupported}},
        {.name = QStringLiteral("setScreenMode"),
         .lockClass = IpcLockClass::Refused,
         .description = QStringLiteral("Assign a screen context to any loaded placement mode by canonical mode ID."),
         .arguments = {{.name = QStringLiteral("screen"),
                        .description = QStringLiteral("The screen ID. Empty uses the focused screen.")},
                       {.name = QStringLiteral("modeId"),
                        .description = QStringLiteral("Canonical mode ID of a loaded placement mode.")},
                       {.name = QStringLiteral("desktop"),
                        .description = QStringLiteral("Virtual desktop number. 0 uses the screen's current desktop."),
                        .minimum = 0},
                       {.name = QStringLiteral("activity"),
                        .description = QStringLiteral("Activity ID. Empty applies to all activities.")},
                       {.name = QStringLiteral("sessionOnly"),
                        .description = QStringLiteral("Keep the mode switch in memory for this session only.")}},
         .result = {.description = QStringLiteral("Applied mode assignment summary."),
                    .fields = {field("screen", "string", "Resolved effective screen ID."),
                               field("desktop", "integer", "Resolved virtual desktop number."),
                               field("activity", "string",
                                     "Assigned activity ID, or empty when applied to all activities."),
                               field("modeId", "string", "Assigned canonical mode ID."),
                               field("activeModeId", "string", "Live active mode ID on the screen after applying."),
                               field("sessionOnly", "boolean", "Whether the assignment was session-only.")}},
         .errors = {noScreenInfo(), invalidArg, unavailable, refused, serviceUnavailable, writeFailed}},
    };
}

QList<PhosphorIpc::IpcEventInfo> ModesTarget::eventInfo()
{
    return {
        {.name = QString(Event::Changed),
         .description =
             QStringLiteral("The loaded mode registry, mode enablement, or active screen membership changed."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`revision` grows by one with each event.")}},
         .query = QStringLiteral("list")},
        {.name = QString(Event::StateChanged),
         .description = QStringLiteral("A screen's active placement mode or mode state changed."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`screen` is the screen ID and `modeId` is its active mode.")}},
         .query = QStringLiteral("state")},
    };
}

} // namespace PhosphorPlacementIpc
