// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowEligibility.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include "runtime/windowtracker/rules_admission.h"

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorRules/MatchTypes.h>
#include <PhosphorRules/RuleEvaluator.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorRules/WindowQuery.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QHash>
#include <QSet>

#include <algorithm>

namespace PhosphorEngineRuntime {

using namespace RuleAdmission;

namespace {

/// Non-optional context fields that valueForField exposes with sentinel defaults
/// (0 for VirtualDesktop, empty string for Activity) when no WindowMetadata
/// exists. Both polarities must be refused on the sparse fallback query.
const QSet<PhosphorRules::Field>& fallbackUnansweredContextFields()
{
    static const QSet<PhosphorRules::Field> fields = {
        PhosphorRules::Field::VirtualDesktop,
        PhosphorRules::Field::Activity,
    };
    return fields;
}

/// Window-sourced fields other than AppId, built live from FieldRegistry so
/// fields registered later are never missed.
QSet<PhosphorRules::Field> fallbackUnansweredWindowFields()
{
    QSet<PhosphorRules::Field> fields = PhosphorRules::windowSourcedFields();
    fields.remove(PhosphorRules::Field::AppId);
    return fields;
}

} // namespace

QString WindowTracker::canonicalWindowIdForInstance(const QString& instanceId) const
{
    return shellWindowIdFor(instanceId);
}

QString WindowTracker::liveScreenOrMetadataScreenForWindow(const QString& windowId) const
{
    const QString live = liveScreenForWindow(windowId);
    if (!live.isEmpty()) {
        return live;
    }
    if (!m_windowRegistry || !m_service || !m_service->screenManager()) {
        return {};
    }
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(windowId);
    const std::optional<PhosphorEngine::WindowMetadata> meta = m_windowRegistry->metadata(instanceId);
    if (!meta || !meta->positionX || !meta->positionY || !meta->width || !meta->height || *meta->width <= 0
        || *meta->height <= 0) {
        return {};
    }
    const QRect frame(*meta->positionX, *meta->positionY, *meta->width, *meta->height);
    return WindowTrackingInternal::screenContaining(m_service->screenManager(), frame.center());
}

bool WindowTracker::isWindowExcluded(const QString& windowId, const QString& screenId)
{
    if (windowId.isEmpty() || !m_ruleStore || m_ruleStore->ruleSet().isEmpty()) {
        return false;
    }
    QString effectiveScreen = screenId;
    if (!effectiveScreen.isEmpty()) {
        const QString resolved = resolveBusScreen(effectiveScreen, windowId);
        if (!resolved.isEmpty()) {
            effectiveScreen = resolved;
        }
    } else {
        effectiveScreen = liveScreenOrMetadataScreenForWindow(windowId);
    }

    std::optional<PhosphorRules::WindowQuery> query = buildContextualRuleQuery(windowId, effectiveScreen);
    const bool usingSparseFallback = !query.has_value();
    if (usingSparseFallback) {
        QString appId = m_service ? m_service->currentAppIdFor(windowId) : QString();
        if (appId.isEmpty()) {
            appId = PhosphorIdentity::WindowId::extractAppId(windowId);
        }
        if (appId.isEmpty()) {
            return false;
        }
        PhosphorRules::WindowQuery fallback;
        fallback.appId = appId;
        stampScreenAndMode(fallback, windowId, effectiveScreen);
        query = std::move(fallback);
    }
    ensureRuleEvaluator();
    auto admit = admitWith(admissionForStamped(*query), *query);
    if (usingSparseFallback) {
        const QSet<PhosphorRules::Field>& unansweredContext = fallbackUnansweredContextFields();
        QSet<PhosphorRules::Field> unansweredWindow = fallbackUnansweredWindowFields();
        admit = [base = std::move(admit), &unansweredContext,
                 unansweredWindow = std::move(unansweredWindow)](const PhosphorRules::Rule& rule) {
            return base(rule) && !rule.match.referencesAnyField(unansweredContext)
                && !rule.match.negatesAnyField(unansweredWindow);
        };
    }
    return m_ruleEvaluator->resolveFiltered(*query, admit).isExcluded();
}

bool WindowTracker::isWindowExcludedAt(const QString& windowId, const QString& screenId, int desktop,
                                       const QString& activity)
{
    if (windowId.isEmpty() || !m_ruleStore || m_ruleStore->ruleSet().isEmpty()) {
        return false;
    }
    QString effectiveScreen = screenId;
    if (!effectiveScreen.isEmpty()) {
        const QString resolved = resolveBusScreen(effectiveScreen, windowId);
        if (!resolved.isEmpty()) {
            effectiveScreen = resolved;
        }
    } else {
        effectiveScreen = liveScreenOrMetadataScreenForWindow(windowId);
    }

    std::optional<PhosphorRules::WindowQuery> query = buildRuleQueryForWindow(m_windowRegistry, windowId, m_settings);
    const bool usingSparseFallback = !query.has_value();
    if (usingSparseFallback) {
        QString appId = m_service ? m_service->currentAppIdFor(windowId) : QString();
        if (appId.isEmpty()) {
            appId = PhosphorIdentity::WindowId::extractAppId(windowId);
        }
        if (appId.isEmpty()) {
            return false;
        }
        PhosphorRules::WindowQuery fallback;
        fallback.appId = appId;
        query = std::move(fallback);
    }
    if (desktop >= 1) {
        query->virtualDesktop = desktop;
    }
    if (!activity.isEmpty()) {
        query->activity = activity;
    }
    if (!usingSparseFallback) {
        if (const QRect frame = m_frameGeometry.value(shadowWindowId(windowId)); frame.isValid()) {
            query->width = frame.width();
            query->height = frame.height();
            query->positionX = frame.x();
            query->positionY = frame.y();
        }
    }
    stampScreenAndModeAt(*query, effectiveScreen, desktop, activity);

    ensureRuleEvaluator();
    auto admit = admitWith(admissionForStamped(*query), *query);
    if (usingSparseFallback) {
        QSet<PhosphorRules::Field> unansweredContext = fallbackUnansweredContextFields();
        if (desktop >= 1) {
            unansweredContext.remove(PhosphorRules::Field::VirtualDesktop);
        }
        if (!activity.isEmpty()) {
            unansweredContext.remove(PhosphorRules::Field::Activity);
        }
        QSet<PhosphorRules::Field> unansweredWindow = fallbackUnansweredWindowFields();
        admit = [base = std::move(admit), unansweredContext = std::move(unansweredContext),
                 unansweredWindow = std::move(unansweredWindow)](const PhosphorRules::Rule& rule) {
            return base(rule) && !rule.match.referencesAnyField(unansweredContext)
                && !rule.match.negatesAnyField(unansweredWindow);
        };
    }
    return m_ruleEvaluator->resolveFiltered(*query, admit).isExcluded();
}

bool WindowTracker::isWindowEligibleForPlacement(const QString& windowId, const QString& screenId,
                                                 bool exemptFullscreen, bool exemptKeepAbove)
{
    if (windowId.isEmpty()) {
        return false;
    }
    if (m_windowRegistry) {
        const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(windowId);
        if (const std::optional<PhosphorEngine::WindowMetadata> meta = m_windowRegistry->metadata(instanceId)) {
            if (WindowEligibility::isStructurallyUnmanageableWindow(*meta, exemptFullscreen)) {
                return false;
            }
            if (!exemptKeepAbove && meta->keepAbove.value_or(false)) {
                return false;
            }
        }
    }
    return !isWindowExcluded(windowId, screenId);
}

QString WindowTracker::resolveScreenIdForContext(const QString& screenId, const QString& windowId) const
{
    if (screenId.isEmpty()) {
        return {};
    }
    const QString resolved = resolveBusScreen(screenId, windowId);
    return resolved.isEmpty() ? screenId : resolved;
}

bool WindowTracker::isWindowEligibleForTiling(const QString& windowId, const QString& screenId)
{
    return isWindowEligibleForTilingInternal(windowId, screenId, /*ignoreMinimized=*/false, /*ignoreContext=*/false);
}

bool WindowTracker::isWindowEligibleForTilingIgnoringContext(const QString& windowId, const QString& screenId)
{
    return isWindowEligibleForTilingInternal(windowId, screenId, /*ignoreMinimized=*/false, /*ignoreContext=*/true);
}

WindowTracker::TilingEligibilityVerdict WindowTracker::tilingEligibilityForOpen(const QString& windowId,
                                                                                const QString& screenId)
{
    return evaluateTilingEligibility(windowId, screenId, /*ignoreMinimized=*/false, /*ignoreContext=*/false);
}

bool WindowTracker::isWindowEligibleForTilingInternal(const QString& windowId, const QString& screenId,
                                                      bool ignoreMinimized, bool ignoreContext)
{
    return evaluateTilingEligibility(windowId, screenId, ignoreMinimized, ignoreContext)
        == TilingEligibilityVerdict::Eligible;
}

WindowTracker::TilingEligibilityVerdict WindowTracker::evaluateTilingEligibility(const QString& windowId,
                                                                                 const QString& screenId,
                                                                                 bool ignoreMinimized,
                                                                                 bool ignoreContext)
{
    if (windowId.isEmpty()) {
        return TilingEligibilityVerdict::Ineligible;
    }
    QString targetScreen = screenId;
    if (!targetScreen.isEmpty()) {
        const QString resolved = resolveBusScreen(targetScreen, windowId);
        if (!resolved.isEmpty()) {
            targetScreen = resolved;
        }
    } else {
        targetScreen = liveScreenOrMetadataScreenForWindow(windowId);
    }

    std::optional<PhosphorEngine::WindowMetadata> meta;
    if (m_windowRegistry) {
        meta = m_windowRegistry->metadata(PhosphorIdentity::WindowId::extractInstanceId(windowId));
    }

    if (meta) {
        if (!ignoreMinimized && meta->isMinimized.value_or(false)) {
            return TilingEligibilityVerdict::Ineligible;
        }
        // Check context visibility before mode-dependent fullscreen exemption and
        // ActiveLayout-scoped exclusion rules: when a compositor moves a window
        // and switches desktops in one action, setWindowMetadata and windowOpened
        // can arrive before screenDesktopChanged, so the target context's mode
        // and active layout are not active yet. Still reject windows that are
        // structurally unmanageable in every mode right away.
        if (!ignoreContext) {
            const QString currentActivity = m_layoutManager ? m_layoutManager->currentActivity() : QString();
            const int shown = WindowTrackingInternal::shownDesktop(*this, targetScreen);
            if (WindowTrackingInternal::ownDesktopOn(windowDesktopContext(windowId), shown, currentActivity) != 0) {
                if (!WindowEligibility::isStructurallyTileableWindow(
                        *meta,
                        /*exemptFullscreen=*/meta->isFullscreen.value_or(false))) {
                    return TilingEligibilityVerdict::Ineligible;
                }
                return TilingEligibilityVerdict::OffContext;
            }
        }
        const bool exemptFullscreen = meta->isFullscreen.value_or(false) && !targetScreen.isEmpty()
            && m_cachedScrollEngine && m_cachedScrollEngine->isActiveOnScreen(targetScreen);
        if (!WindowEligibility::isStructurallyTileableWindow(*meta, exemptFullscreen)) {
            return TilingEligibilityVerdict::Ineligible;
        }
    }

    QSize frameSize = frameGeometry(windowId).size();
    if (frameSize.isEmpty() && meta && meta->width && meta->height && *meta->width > 0 && *meta->height > 0) {
        frameSize = QSize(*meta->width, *meta->height);
    }
    if (m_settings
        && !WindowEligibility::meetsMinimumWindowSize(frameSize, m_settings->minimumWindowWidth(),
                                                      m_settings->minimumWindowHeight())) {
        return TilingEligibilityVerdict::Ineligible;
    }

    return isWindowExcluded(windowId, targetScreen) ? TilingEligibilityVerdict::Ineligible
                                                    : TilingEligibilityVerdict::Eligible;
}

PhosphorProtocol::SnapAssistCandidateList WindowTracker::getSnapAssistCandidates(const QString& screenId,
                                                                                 const QString& excludeWindowId,
                                                                                 const QString& requireSnappedWindowId)
{
    PhosphorProtocol::SnapAssistCandidateList candidates;
    if (!m_service || !m_windowRegistry) {
        return candidates;
    }

    QString resolvedScreen;
    if (!screenId.isEmpty()) {
        resolvedScreen = resolveBusScreen(screenId);
        if (resolvedScreen.isEmpty()) {
            return candidates;
        }
    }

    QSet<QString> snappedCanonicalIds;
    QSet<QString> snappedAppIds;
    const QStringList snappedList = m_service->snappedWindows();
    for (const QString& id : snappedList) {
        if (id.isEmpty()) {
            continue;
        }
        snappedCanonicalIds.insert(shadowWindowId(id));
        QString appId = m_service->currentAppIdFor(id);
        if (appId.isEmpty()) {
            appId = PhosphorIdentity::WindowId::extractAppId(id);
        }
        if (!appId.isEmpty()) {
            snappedAppIds.insert(appId);
        }
    }

    if (!requireSnappedWindowId.isEmpty() && !snappedCanonicalIds.contains(shadowWindowId(requireSnappedWindowId))) {
        return candidates;
    }

    struct EligibleWindow
    {
        QString canonicalId;
        QString shadowId;
        QString screenId;
        QString appId;
        PhosphorEngine::WindowMetadata metadata;
    };

    QStringList instanceIds = m_windowRegistry->instanceIds();
    std::sort(instanceIds.begin(), instanceIds.end());

    QVector<EligibleWindow> eligible;
    eligible.reserve(instanceIds.size());
    QHash<QString, int> appIdCounts;

    for (const QString& instanceId : std::as_const(instanceIds)) {
        const std::optional<PhosphorEngine::WindowMetadata> meta = m_windowRegistry->metadata(instanceId);
        if (!meta) {
            continue;
        }
        const QString canonicalId = canonicalWindowIdForInstance(instanceId);
        const QString winScreen = liveScreenOrMetadataScreenForWindow(canonicalId);
        if (!isWindowEligibleForPlacement(canonicalId, winScreen)) {
            continue;
        }
        QString appId = meta->appId;
        if (appId.isEmpty()) {
            appId = PhosphorIdentity::WindowId::extractAppId(canonicalId);
        }
        ++appIdCounts[appId];
        eligible.append(EligibleWindow{
            canonicalId,
            shadowWindowId(canonicalId),
            winScreen,
            appId,
            *meta,
        });
    }

    std::sort(eligible.begin(), eligible.end(), [](const EligibleWindow& a, const EligibleWindow& b) {
        return a.canonicalId < b.canonicalId;
    });

    const QString excludeCanonical = excludeWindowId.isEmpty() ? QString() : shadowWindowId(excludeWindowId);
    const QString currentActivity = m_layoutManager ? m_layoutManager->currentActivity() : QString();

    for (const EligibleWindow& item : std::as_const(eligible)) {
        if (item.metadata.isMinimized.value_or(false)) {
            continue;
        }
        if (!resolvedScreen.isEmpty()) {
            if (item.screenId.isEmpty()
                || !PhosphorIdentity::VirtualScreenId::samePhysical(item.screenId, resolvedScreen)) {
                continue;
            }
        }
        const QString desktopScreen = !item.screenId.isEmpty() ? item.screenId : resolvedScreen;
        const int shown = WindowTrackingInternal::shownDesktop(*this, desktopScreen);
        if (WindowTrackingInternal::ownDesktopOn(windowDesktopContext(item.canonicalId), shown, currentActivity) != 0) {
            continue;
        }
        if (!excludeCanonical.isEmpty() && item.shadowId == excludeCanonical) {
            continue;
        }
        if (snappedCanonicalIds.contains(item.shadowId)) {
            continue;
        }
        if (!item.appId.isEmpty() && snappedAppIds.contains(item.appId) && appIdCounts.value(item.appId, 0) <= 1) {
            continue;
        }

        const QString iconSource = !item.appId.isEmpty() ? item.appId : item.metadata.desktopFile;
        QString iconName = PhosphorIdentity::WindowId::deriveShortName(iconSource);
        if (iconName.isEmpty()) {
            iconName = QStringLiteral("application-x-executable");
        }

        PhosphorProtocol::SnapAssistCandidate candidate;
        candidate.windowId = item.canonicalId;
        candidate.icon = iconName;
        candidate.caption = item.metadata.title;
        candidates.append(std::move(candidate));
    }

    return candidates;
}

} // namespace PhosphorEngineRuntime
