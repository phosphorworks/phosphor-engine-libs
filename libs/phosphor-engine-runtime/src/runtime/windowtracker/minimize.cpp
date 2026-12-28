// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorContext/IContextResolver.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QScopeGuard>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace PhosphorEngineRuntime {

void WindowTracker::setMinimizeFloatPolicy(bool enabled, int minimizeDebounceMs, int unminimizeGraceMs)
{
    const int clampedDebounce = qMax(0, minimizeDebounceMs);
    const int clampedGrace = qMax(0, unminimizeGraceMs);
    m_minimizeFloatDebounceMs = clampedDebounce;
    m_unminimizeUnfloatGraceMs = clampedGrace;
    if (m_minimizeFloatPolicyEnabled == enabled) {
        return;
    }
    m_minimizeFloatPolicyEnabled = enabled;
    if (!enabled) {
        // The windows that the policy floats keep their record, so that the
        // float ends when the window is shown again.
        cancelPendingMinimizeTimers();
        return;
    }
    // Claim already-minimized windows present in WindowRegistry when the policy turns on.
    if (m_windowRegistry) {
        const QStringList instances = m_windowRegistry->instanceIds();
        for (const QString& instanceId : instances) {
            const auto meta = m_windowRegistry->metadata(instanceId);
            if (meta && meta->isMinimized.value_or(false)) {
                handleMinimizeStateChanged(m_windowRegistry->canonicalizeForLookup(instanceId), true,
                                           /*atAppear=*/true);
            }
        }
    }
}

bool WindowTracker::minimizeFloatPolicyEnabled() const
{
    return m_minimizeFloatPolicyEnabled;
}

int WindowTracker::minimizeFloatDebounceMs() const
{
    return m_minimizeFloatDebounceMs;
}

int WindowTracker::unminimizeUnfloatGraceMs() const
{
    return m_unminimizeUnfloatGraceMs;
}

WindowTracker::MinimizeScreenMode WindowTracker::minimizeModeForScreen(const QString& screenId) const
{
    if (screenId.isEmpty()) {
        return MinimizeScreenMode::Snapping;
    }
    if (m_autotileEngine && m_autotileEngine->isActiveOnScreen(screenId)) {
        return MinimizeScreenMode::Autotile;
    }
    if (m_scrollEngine && m_scrollEngine->isActiveOnScreen(screenId)) {
        return MinimizeScreenMode::Scrolling;
    }
    return MinimizeScreenMode::Snapping;
}

QString WindowTracker::resolveScreenForMinimize(const QString& windowId) const
{
    QString screenId = liveScreenOrMetadataScreenForWindow(windowId);
    if (screenId.isEmpty() && m_service) {
        screenId = m_service->screenForWindow(windowId);
    }
    return screenId;
}

bool WindowTracker::isWindowFloatingInMode(const QString& shadowId, const QString& screenId,
                                           MinimizeScreenMode mode) const
{
    if (shadowId.isEmpty()) {
        return false;
    }
    if (mode == MinimizeScreenMode::Autotile) {
        if (!m_autotileEngine) {
            return false;
        }
        return m_autotileEngine->isWindowTracked(shadowId) && !m_autotileEngine->isWindowTiled(shadowId)
            && (screenId.isEmpty()
                || PhosphorScreens::ScreenIdentity::screensMatch(m_autotileEngine->screenForTrackedWindow(shadowId),
                                                                 screenId));
    }
    if (mode == MinimizeScreenMode::Scrolling) {
        if (!m_scrollEngine) {
            return false;
        }
        return m_scrollEngine->isWindowTracked(shadowId) && !m_scrollEngine->isWindowTiled(shadowId)
            && (screenId.isEmpty()
                || PhosphorScreens::ScreenIdentity::screensMatch(m_scrollEngine->screenForTrackedWindow(shadowId),
                                                                 screenId));
    }
    if (m_cachedSnapEngine) {
        return m_cachedSnapEngine->isFloating(shadowId);
    }
    return m_service && m_service->isWindowFloating(shadowId);
}

bool WindowTracker::isWindowManagedForMinimize(const QString& windowId, const QString& screenId,
                                               MinimizeScreenMode mode)
{
    if (windowId.isEmpty() || screenId.isEmpty() || !m_service) {
        return false;
    }
    if (WindowTrackingInternal::onOptOutContext(*this, windowId, screenId)) {
        return false;
    }
    if (m_contextResolver && m_contextResolver->isDisabled(m_contextResolver->handleFor(screenId))) {
        return false;
    }
    if (mode == MinimizeScreenMode::Autotile) {
        if (m_autotileEngine
            && PhosphorScreens::ScreenIdentity::screensMatch(m_autotileEngine->heldScreenForWindow(windowId),
                                                             screenId)) {
            return true;
        }
        return isWindowEligibleForTilingInternal(windowId, screenId, /*ignoreMinimized=*/true);
    }
    if (mode == MinimizeScreenMode::Scrolling) {
        if (m_scrollEngine
            && PhosphorScreens::ScreenIdentity::screensMatch(m_scrollEngine->heldScreenForWindow(windowId), screenId)) {
            return true;
        }
        return isWindowEligibleForTilingInternal(windowId, screenId, /*ignoreMinimized=*/true);
    }
    if (m_cachedSnapEngine) {
        const auto* const state = static_cast<const PhosphorSnapEngine::SnapState*>(
            std::as_const(*m_cachedSnapEngine).stateForScreen(screenId));
        return state && m_cachedSnapEngine->holdsWindowInState(windowId, state) && state->isWindowSnapped(windowId);
    }
    const QString currentActivity = m_layoutManager ? m_layoutManager->currentActivity() : QString();
    const int shown = WindowTrackingInternal::shownDesktop(*this, screenId);
    return !m_service->zoneForWindow(windowId).isEmpty()
        && PhosphorScreens::ScreenIdentity::screensMatch(m_service->screenForWindow(windowId), screenId)
        && WindowTrackingInternal::ownDesktopOn(windowDesktopContext(windowId), shown, currentActivity) == 0;
}

void WindowTracker::cancelPendingMinimizeTimer(const QString& shadowId)
{
    if (const QPointer<QTimer> timer = m_pendingMinimizeFloats.take(shadowId).timer) {
        timer->stop();
        timer->deleteLater();
    }
}

void WindowTracker::cancelPendingUnminimizeTimer(const QString& shadowId)
{
    if (const QPointer<QTimer> timer = m_pendingUnminimizeUnfloats.take(shadowId)) {
        timer->stop();
        timer->deleteLater();
    }
}

void WindowTracker::clearMinimizeFloatState(const QString& windowId)
{
    if (windowId.isEmpty()) {
        return;
    }
    const QString shadowId = shadowWindowId(windowId);
    cancelPendingMinimizeTimer(shadowId);
    cancelPendingUnminimizeTimer(shadowId);
    m_minimizeSuspensionRecords.remove(shadowId);
    m_suspendedPlaces.remove(shadowId);
    m_owedFloatPlaces.remove(shadowId);
    if (shadowId != windowId) {
        cancelPendingMinimizeTimer(windowId);
        cancelPendingUnminimizeTimer(windowId);
        m_minimizeSuspensionRecords.remove(windowId);
    }
}

void WindowTracker::cancelPendingMinimizeTimers()
{
    const auto pendingMin = std::exchange(m_pendingMinimizeFloats, {});
    for (const PendingMinimizeFloat& pending : pendingMin) {
        if (pending.timer) {
            pending.timer->stop();
            pending.timer->deleteLater();
        }
    }
}

void WindowTracker::clearAllMinimizeFloatState()
{
    cancelPendingMinimizeTimers();
    const auto pendingUnmin = std::exchange(m_pendingUnminimizeUnfloats, {});
    for (const QPointer<QTimer>& timer : pendingUnmin) {
        if (timer) {
            timer->stop();
            timer->deleteLater();
        }
    }
    m_minimizeSuspensionRecords.clear();
}

void WindowTracker::pruneMinimizeFloatState(const QSet<QString>& aliveInstances)
{
    const auto isGone = [&aliveInstances](const auto& entry) {
        return !aliveInstances.contains(PhosphorIdentity::WindowId::extractInstanceId(entry.key()));
    };
    const auto stopGone = [&isGone](const auto& entry, QTimer* timer) {
        if (!isGone(entry)) {
            return false;
        }
        if (timer) {
            timer->stop();
            timer->deleteLater();
        }
        return true;
    };
    m_pendingMinimizeFloats.removeIf([&stopGone](const auto& entry) {
        return stopGone(entry, entry.value().timer);
    });
    m_pendingUnminimizeUnfloats.removeIf([&stopGone](const auto& entry) {
        return stopGone(entry, entry.value());
    });
    m_minimizeSuspensionRecords.removeIf(isGone);
    m_suspendedPlaces.removeIf(isGone);
    m_owedFloatPlaces.removeIf(isGone);
}

void WindowTracker::noteSuspendedPlace(const QString& windowId, PhosphorEngine::IPlacementEngine* engine,
                                       const PhosphorEngine::PlacementStateKey& key)
{
    PhosphorEngine::PlacementEngineBase* const holder = engine == m_autotileEngine.data() ? m_autotileEngine.data()
        : engine == m_scrollEngine.data()                                                 ? m_scrollEngine.data()
                                                                                          : nullptr;
    const QString shadowId = shadowWindowId(windowId);
    const PhosphorEngine::IPlacementState* const state =
        holder ? std::as_const(*holder).stateForContext(key.screenId, key.desktop, key.activity) : nullptr;
    if (!state || !state->isFloating(shadowId)) {
        return;
    }
    QList<SuspendedPlace>& places = m_suspendedPlaces[shadowId];
    const bool isNoted = std::ranges::any_of(places, [&](const SuspendedPlace& place) {
        return place.engine == holder && place.key == key;
    });
    if (!isNoted) {
        places.append({holder, key});
    }
}

bool WindowTracker::isSuspendedPlace(const QString& windowId, const QString& engineId,
                                     const PhosphorEngine::PlacementStateKey& key) const
{
    const auto places = m_suspendedPlaces.constFind(shadowWindowId(windowId));
    return places != m_suspendedPlaces.cend() && std::ranges::any_of(*places, [&](const SuspendedPlace& place) {
               return place.engine && place.engine->engineId() == engineId && place.key == key;
           });
}

void WindowTracker::noteCopiedSuspension(const QString& windowId, PhosphorEngine::IPlacementEngine* engine,
                                         const PhosphorEngine::PlacementStateKey& key, bool isSuspended)
{
    // The first place of the window tells that its float is not that of the user.
    if (isSuspended || m_suspendedPlaces.contains(shadowWindowId(windowId))) {
        noteSuspendedPlace(windowId, engine, key);
    }
}

bool WindowTracker::liftSuspensionFloatsOutOfView(const QString& windowId)
{
    const QString shadowId = shadowWindowId(windowId);
    const bool hadSnapFloat = m_cachedSnapEngine && m_cachedSnapEngine->endMinimizeFloatsOutOfView(shadowId);
    const bool hadPlace = m_suspendedPlaces.contains(shadowId);
    QList<SuspendedPlace> places = m_suspendedPlaces.take(shadowId);
    places.removeIf([&shadowId](const SuspendedPlace& place) {
        if (!place.engine) {
            return true;
        }
        // The engine leaves the context in view alone.
        place.engine->liftFloatInHiddenContext(shadowId, place.key);
        const PhosphorEngine::IPlacementState* const state =
            std::as_const(*place.engine).stateForContext(place.key.screenId, place.key.desktop, place.key.activity);
        return !state || !state->isFloating(shadowId);
    });
    if (!places.isEmpty()) {
        m_suspendedPlaces.insert(shadowId, places);
    }
    return hadSnapFloat || hadPlace;
}

bool WindowTracker::isUserFloatInView(const QString& windowId, const QString& screenId,
                                      const PhosphorEngine::PlacementEngineBase* engine) const
{
    if (!engine) {
        return false;
    }
    if (engine != m_snapEngine.data()) {
        const bool isTiling = m_cachedAutotileEngine && engine == m_cachedAutotileEngine.data();
        return PhosphorScreens::ScreenIdentity::screensMatch(engine->heldScreenForWindow(windowId), screenId)
            && (isTiling ? m_cachedAutotileEngine->isUserFloat(windowId) : holdsUserFloat(engine, windowId));
    }
    const auto* const state = m_cachedSnapEngine
        ? static_cast<const PhosphorSnapEngine::SnapState*>(std::as_const(*m_cachedSnapEngine).stateForScreen(screenId))
        : nullptr;
    // A float that came back without a position is in no store of a desktop yet.
    return (state && state->isFloating(windowId) && !state->isMinimizeFloat(windowId))
        || (m_cachedSnapEngine && !m_cachedSnapEngine->heldKeyForWindow(windowId)
            && m_cachedSnapEngine->isFloating(windowId) && m_cachedSnapEngine->isUserFloat(windowId));
}

bool WindowTracker::endMinimizeOnUserFloat(const QString& windowId, const QString& screenId)
{
    const QString shadowId = shadowWindowId(windowId);
    if (!m_service || !m_service->isSuspensionFloat(shadowId)
        || !isUserFloatInView(shadowId, screenId, engineOnScreen(screenId))) {
        return false;
    }
    qCInfo(lcDbusWindow) << "The minimize of" << shadowId << "ended on" << screenId << "where the user floats it";
    const bool hadPlaceElsewhere = liftSuspensionFloatsOutOfView(shadowId);
    m_suspendedPlaces.remove(shadowId);
    m_minimizeSuspensionRecords.remove(shadowId);
    m_service->clearSuspensionFloat(shadowId);
    relayWindowFloatingChanged(windowId, true, screenId);
    if (hadPlaceElsewhere) {
        // Nothing moves a minimized window, so its frame is still that of the other desktop.
        restoreValidatedPreTileGeometry(windowId, screenId);
    }
    return true;
}

bool WindowTracker::isWindowOffView(const QString& windowId, const QString& screenId) const
{
    return WindowTrackingInternal::ownDesktopOn(windowDesktopContext(windowId),
                                                WindowTrackingInternal::shownDesktop(*this, screenId),
                                                m_layoutManager ? m_layoutManager->currentActivity() : QString())
        != 0;
}

void WindowTracker::endMinimizeOffView(const QString& windowId, const QString& screenId)
{
    const QString shadowId = shadowWindowId(windowId);
    liftSuspensionFloatsOutOfView(shadowId);
    m_suspendedPlaces.remove(shadowId);
    m_minimizeSuspensionRecords.remove(shadowId);
    m_service->clearSuspensionFloat(shadowId);
    relayWindowFloatingChanged(windowId, m_service->isWindowFloating(shadowId), screenId);
}

bool WindowTracker::hasPlaceOnlyOutOfView(const PhosphorEngine::IPlacementEngine* engine, const QString& windowId,
                                          const QString& screenId) const
{
    if (!engine || (engine != m_autotileEngine.data() && engine != m_scrollEngine.data()) || !m_windowRegistry
        || !m_windowRegistry->contains(PhosphorIdentity::WindowId::extractInstanceId(windowId))
        || !engine->heldScreenForWindow(windowId).isEmpty()) {
        return false;
    }
    const std::optional<PhosphorEngine::PlacementStateKey> key = engine->heldKeyForWindow(windowId);
    return key && PhosphorScreens::ScreenIdentity::screensMatch(key->screenId, screenId)
        && m_service->isOnDesktop(windowId, key->desktop)
        && m_service->isOnDesktop(windowId, WindowTrackingInternal::shownDesktop(*this, screenId));
}

void WindowTracker::renameSuspendedPlaces(const QString& oldId, const QString& newId)
{
    for (QList<SuspendedPlace>& places : m_suspendedPlaces) {
        for (SuspendedPlace& place : places) {
            PhosphorEngine::renamePlacementKeyValue(place.key, oldId, newId);
        }
    }
    const auto rename = [&](QString& screenId) {
        PhosphorEngine::PlacementStateKey key{screenId, 0, QString()};
        PhosphorEngine::renamePlacementKeyValue(key, oldId, newId);
        screenId = key.screenId;
    };
    for (QString& screenId : m_owedFloatPlaces) {
        rename(screenId);
    }
    for (MinimizeSuspensionRecord& record : m_minimizeSuspensionRecords) {
        rename(record.screenId);
    }
    for (PendingMinimizeFloat& pending : m_pendingMinimizeFloats) {
        rename(pending.screenId);
    }
}

void WindowTracker::copySuspendedPlaces(PhosphorEngine::PlacementEngineBase* engine,
                                        const PhosphorEngine::PlacementStateKey& key,
                                        const PhosphorEngine::PlacementStateKey& newKey)
{
    const QStringList windowIds = m_suspendedPlaces.keys();
    for (const QString& windowId : windowIds) {
        if (isSuspendedPlace(windowId, engine->engineId(), key)) {
            noteSuspendedPlace(windowId, engine, newKey);
        }
    }
}

void WindowTracker::moveSuspendedPlaces(const PhosphorEngine::PlacementEngineBase* engine,
                                        const PhosphorEngine::PlacementStateKey& oldKey,
                                        const PhosphorEngine::PlacementStateKey& newKey)
{
    for (QList<SuspendedPlace>& places : m_suspendedPlaces) {
        // The state that was in the new context is gone.
        places.removeIf([&](const SuspendedPlace& place) {
            return place.engine == engine && place.key == newKey;
        });
        for (SuspendedPlace& place : places) {
            if (place.engine == engine && place.key == oldKey) {
                place.key = newKey;
            }
        }
    }
}

void WindowTracker::remapSuspendedPlaces(const PhosphorEngine::DesktopRemap& remap)
{
    for (QList<SuspendedPlace>& places : m_suspendedPlaces) {
        for (SuspendedPlace& place : places) {
            place.key.desktop = remap.map(place.key.desktop);
        }
        places.removeIf([](const SuspendedPlace& place) {
            return place.key.desktop == 0;
        });
    }
}

void WindowTracker::commitMinimizeFloat(const QString& windowId, const QString& expectedScreenId)
{
    if (!m_minimizeFloatPolicyEnabled || !m_service || !m_windowRegistry || windowId.isEmpty()) {
        return;
    }
    const QString shadowId = shadowWindowId(windowId);
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(shadowId);
    if (!m_windowRegistry->contains(instanceId) || !m_windowRegistry->minimizedState(shadowId).value_or(false)) {
        return;
    }
    const QString currentScreenId = resolveScreenForMinimize(shadowId);
    if (currentScreenId.isEmpty()
        || (!expectedScreenId.isEmpty()
            && !PhosphorScreens::ScreenIdentity::screensMatch(currentScreenId, expectedScreenId))) {
        return;
    }
    const MinimizeScreenMode mode = minimizeModeForScreen(currentScreenId);
    if (isWindowFloatingInMode(shadowId, currentScreenId, mode)) {
        return;
    }
    if (!isWindowManagedForMinimize(shadowId, currentScreenId, mode)) {
        return;
    }
    m_minimizeSuspensionRecords.insert(shadowId, MinimizeSuspensionRecord{currentScreenId, mode});
    m_service->markSuspensionFloat(shadowId);
    qCInfo(lcDbusWindow) << "Minimize policy: floating minimized window" << shadowId << "on" << currentScreenId;
    setWindowFloatingForScreen(shadowId, currentScreenId, true);
    if (!isWindowFloatingInMode(shadowId, currentScreenId, mode)) {
        m_minimizeSuspensionRecords.remove(shadowId);
        m_service->clearSuspensionFloat(shadowId);
    }
}

void WindowTracker::commitUnminimizeUnfloat(const QString& windowId)
{
    if (!m_service || !m_windowRegistry || windowId.isEmpty()) {
        return;
    }
    const QString shadowId = shadowWindowId(windowId);
    if (!m_minimizeFloatPolicyEnabled && !m_minimizeSuspensionRecords.contains(shadowId)) {
        return;
    }
    const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(shadowId);
    if (!m_windowRegistry->contains(instanceId)) {
        m_minimizeSuspensionRecords.remove(shadowId);
        return;
    }
    // Require an explicit non-minimized state before restoring.
    if (m_windowRegistry->minimizedState(shadowId).value_or(true)) {
        return;
    }
    if (endMinimizeOnUserFloat(shadowId, resolveScreenForMinimize(shadowId))) {
        return;
    }
    // The desktop can change in the grace. The one where the window was restored is then out of view.
    liftSuspensionFloatsOutOfView(shadowId);
    // A float in view that the rest of this function does not end is a normal float from now on.
    const auto forgetPlaces = qScopeGuard([this, &shadowId] {
        m_suspendedPlaces.remove(shadowId);
    });
    if (!m_service->isSuspensionFloat(shadowId)) {
        m_minimizeSuspensionRecords.remove(shadowId);
        return;
    }
    const QString currentScreenId = resolveScreenForMinimize(shadowId);
    if (currentScreenId.isEmpty()) {
        m_service->clearSuspensionFloat(shadowId);
        m_minimizeSuspensionRecords.remove(shadowId);
        return;
    }
    if (isWindowExcluded(shadowId, currentScreenId)) {
        m_service->clearSuspensionFloat(shadowId);
        m_minimizeSuspensionRecords.remove(shadowId);
        return;
    }
    const MinimizeScreenMode mode = minimizeModeForScreen(currentScreenId);
    // The window keeps a place that it had, for example as a full screen tile.
    const PhosphorEngine::PlacementEngineBase* const engine = engineOnScreen(currentScreenId);
    const bool isHeld =
        engine && PhosphorScreens::ScreenIdentity::screensMatch(engine->heldScreenForWindow(shadowId), currentScreenId);
    const bool isTiling = mode == MinimizeScreenMode::Autotile || mode == MinimizeScreenMode::Scrolling;
    // A window without a suspended place in view floated there before the minimize, for example by a rule.
    const auto heldKey = isHeld ? engine->heldKeyForWindow(shadowId) : std::nullopt;
    const bool isSuspendedHere = heldKey && isSuspendedPlace(shadowId, engine->engineId(), *heldKey);
    if (isTiling && isHeld && !isSuspendedHere && isWindowFloatingInMode(shadowId, currentScreenId, mode)) {
        m_service->clearSuspensionFloat(shadowId);
        m_minimizeSuspensionRecords.remove(shadowId);
        return;
    }
    if (isTiling && !isHeld && !isWindowEligibleForTiling(shadowId, currentScreenId)) {
        m_service->clearSuspensionFloat(shadowId);
        m_minimizeSuspensionRecords.remove(shadowId);
        return;
    }
    qCInfo(lcDbusWindow) << "Minimize policy: unfloating unminimized window" << shadowId << "on" << currentScreenId;
    setWindowFloatingForScreen(shadowId, currentScreenId, false);
    if (!m_service->isSuspensionFloat(shadowId)) {
        m_minimizeSuspensionRecords.remove(shadowId);
    }
}

void WindowTracker::suspendMinimizedInView(const QStringList& screenIds)
{
    if (!m_minimizeFloatPolicyEnabled || !m_windowRegistry) {
        return;
    }
    const QStringList instances = m_windowRegistry->instanceIds();
    for (const QString& instanceId : instances) {
        const QString shadowId = shadowWindowId(m_windowRegistry->canonicalizeForLookup(instanceId));
        if (!m_windowRegistry->minimizedState(shadowId).value_or(false)) {
            continue;
        }
        const QString screenId = resolveScreenForMinimize(shadowId);
        const PhosphorEngine::PlacementEngineBase* const engine =
            screenIds.contains(screenId) ? engineOnScreen(screenId) : nullptr;
        if (engine && (engine == m_snapEngine.data() || !engine->heldScreenForWindow(shadowId).isEmpty())) {
            handleMinimizeStateChanged(shadowId, true, /*atAppear=*/true);
        }
    }
}

void WindowTracker::handleMinimizeStateChanged(const QString& windowId, bool minimized, bool atAppear)
{
    if (!m_service || windowId.isEmpty()) {
        return;
    }
    const QString shadowId = shadowWindowId(windowId);
    if (!m_minimizeFloatPolicyEnabled && (minimized || !m_minimizeSuspensionRecords.contains(shadowId))) {
        return;
    }

    if (minimized) {
        // Re-minimizing during the unminimize grace cancels the deferred restore.
        cancelPendingUnminimizeTimer(shadowId);
        if (m_pendingMinimizeFloats.contains(shadowId)) {
            return;
        }
        const QString screenId = resolveScreenForMinimize(shadowId);
        const MinimizeScreenMode mode = minimizeModeForScreen(screenId);
        if (isWindowFloatingInMode(shadowId, screenId, mode)) {
            return;
        }
        if (!isWindowManagedForMinimize(shadowId, screenId, mode)) {
            return;
        }
        if (atAppear || m_minimizeFloatDebounceMs <= 0) {
            commitMinimizeFloat(shadowId, screenId);
            return;
        }
        auto* timer = new QTimer(this);
        timer->setSingleShot(true);
        timer->setInterval(m_minimizeFloatDebounceMs);
        m_pendingMinimizeFloats.insert(shadowId, PendingMinimizeFloat{timer, screenId});
        connect(timer, &QTimer::timeout, this, [this, shadowId, timer]() {
            timer->deleteLater();
            if (m_pendingMinimizeFloats.value(shadowId).timer != timer) {
                return;
            }
            // The output can have a new id since the start.
            commitMinimizeFloat(shadowId, m_pendingMinimizeFloats.take(shadowId).screenId);
        });
        timer->start();
        return;
    }

    // Cancel a pending debounced minimize to absorb spurious flicker pairs.
    if (m_pendingMinimizeFloats.contains(shadowId)) {
        cancelPendingMinimizeTimer(shadowId);
        qCDebug(lcDbusWindow) << "Minimize policy: coalesced transient minimize cycle for" << shadowId;
        return;
    }
    if (!m_service->isSuspensionFloat(shadowId)) {
        m_minimizeSuspensionRecords.remove(shadowId);
        return;
    }
    // A fresh unminimize edge replaces any existing deferred restore timer.
    cancelPendingUnminimizeTimer(shadowId);

    const QString currentScreenId = resolveScreenForMinimize(shadowId);
    const MinimizeScreenMode currentMode = minimizeModeForScreen(currentScreenId);
    const auto recIt = m_minimizeSuspensionRecords.constFind(shadowId);
    const bool contextChanged = (recIt == m_minimizeSuspensionRecords.constEnd())
        || !PhosphorScreens::ScreenIdentity::screensMatch(recIt->screenId, currentScreenId)
        || recIt->mode != currentMode;
    if (contextChanged || m_unminimizeUnfloatGraceMs <= 0) {
        commitUnminimizeUnfloat(shadowId);
        return;
    }

    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(m_unminimizeUnfloatGraceMs);
    m_pendingUnminimizeUnfloats.insert(shadowId, timer);
    connect(timer, &QTimer::timeout, this, [this, shadowId, timer]() {
        if (m_pendingUnminimizeUnfloats.value(shadowId) == timer) {
            m_pendingUnminimizeUnfloats.remove(shadowId);
        }
        timer->deleteLater();
        commitUnminimizeUnfloat(shadowId);
    });
    timer->start();
}

bool WindowTracker::restoreValidatedPreTileGeometry(const QString& windowId, const QString& screenId)
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    if (!getValidatedPreTileGeometryForScreen(windowId, screenId, x, y, width, height)) {
        return false;
    }
    Q_EMIT applyGeometryRequested(windowId, x, y, width, height, QString(), screenId, false,
                                  static_cast<int>(PhosphorProtocol::PlacementPurpose::Restatement));
    return true;
}

QStringList WindowTracker::spanningFloats(const PhosphorEngine::PlacementEngineBase* engine,
                                          const QString& screenId) const
{
    const PhosphorEngine::IPlacementState* const state = engine ? engine->stateForScreen(screenId) : nullptr;
    if (!state || !m_service || !m_windowRegistry) {
        return {};
    }
    const bool hasActivities = m_layoutManager && !m_layoutManager->currentActivity().isEmpty();
    QStringList floats = state->floatingWindows();
    floats.removeIf([&](const QString& windowId) {
        const auto meta = m_windowRegistry->metadata(PhosphorIdentity::WindowId::extractInstanceId(windowId));
        const bool spans = meta
            && (m_service->isWindowSticky(windowId) || meta->virtualDesktops.size() > 1 || meta->activities.size() > 1
                || (hasActivities && meta->activity.isEmpty()));
        return !spans || m_service->isSuspensionFloat(windowId) || isInteractiveDragWindow(windowId);
    });
    return floats;
}

void WindowTracker::recordFloatsInView(const QStringList& screenIds)
{
    for (const QString& screenId : screenIds) {
        const QStringList floats = spanningFloats(engineOnScreen(screenId), screenId);
        for (const QString& windowId : floats) {
            // The end of the free frame recorded the place already (recordFloatBeforeState).
            if (!m_windowRegistry->minimizedState(windowId).value_or(false)
                && !m_windowRegistry->fillsOutputState(windowId).value_or(false)) {
                // Only the place: the layout registry answers for the next desktop already.
                m_service->recordFreeGeometry(windowId, screenId, frameGeometry(windowId), true);
            }
        }
    }
}

void WindowTracker::recordFloatBeforeState(const QString& windowId)
{
    const QString screenId = resolveScreenForMinimize(windowId);
    const QRect frame = frameGeometry(windowId);
    // The frame of a maximize can come before the state.
    if (PhosphorScreens::ScreenManager* const screens = m_service ? m_service->screenManager() : nullptr;
        screens && frame.contains(screens->screenAvailableGeometry(screenId))) {
        return;
    }
    if (spanningFloats(engineOnScreen(screenId), screenId).contains(shadowWindowId(windowId))) {
        m_service->recordFreeGeometry(windowId, screenId, frame, true);
    }
}

void WindowTracker::placeFloatsInView(const QStringList& screenIds)
{
    for (const QString& screenId : screenIds) {
        m_owedFloatPlaces.removeIf([&screenId](const auto& owed) {
            return owed.value() == screenId;
        });
        const PhosphorEngine::PlacementEngineBase* const engine = engineOnScreen(screenId);
        const QStringList floats = spanningFloats(engine, screenId);
        for (const QString& windowId : floats) {
            const QString shadowId = shadowWindowId(windowId);
            const bool isAtTile = isSettledManagedFrame(windowId, frameGeometry(windowId));
            // Else the place is the one that the user gave it.
            if (!isAtTile && !isAnswerDue(shadowId)) {
                continue;
            }
            if (m_windowRegistry->minimizedState(windowId).value_or(false)
                || m_windowRegistry->fillsOutputState(windowId).value_or(false)) {
                m_owedFloatPlaces.insert(shadowId, screenId);
            } else if (engine != m_snapEngine.data() || !isAtTile) {
                placeFloat(windowId, screenId);
            }
        }
    }
}

void WindowTracker::placeOwedFloat(const QString& windowId)
{
    const QString shadowId = shadowWindowId(windowId);
    const auto owed = m_owedFloatPlaces.constFind(shadowId);
    if (owed == m_owedFloatPlaces.cend() || m_windowRegistry->minimizedState(shadowId).value_or(false)
        || m_windowRegistry->fillsOutputState(shadowId).value_or(false)) {
        return;
    }
    const QString screenId = *owed;
    m_owedFloatPlaces.erase(owed);
    if (spanningFloats(engineOnScreen(screenId), screenId).contains(shadowId)) {
        placeFloat(shadowId, screenId);
    }
}

void WindowTracker::placeFloat(const QString& windowId, const QString& screenId)
{
    const auto place = m_service->validatedUnmanagedGeometry(windowId, screenId);
    if (place) {
        Q_EMIT applyGeometryRequested(windowId, place->x(), place->y(), place->width(), place->height(), QString(),
                                      screenId, false,
                                      static_cast<int>(PhosphorProtocol::PlacementPurpose::Restatement));
    }
}

} // namespace PhosphorEngineRuntime
