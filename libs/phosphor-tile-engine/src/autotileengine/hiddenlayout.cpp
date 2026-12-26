// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The layout of a desktop that changes while it is not in view. The clients get
// their new sizes before the desktop shows. Only a copy of the state is laid
// out: the switch to the desktop lays the state out itself.

#include <PhosphorTileEngine/AutotileEngine.h>

#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>

#include "engine_internal.h"
#include "tileenginelogging.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace PhosphorTileEngine {

void AutotileEngine::setHiddenLeftOutProvider(std::function<QStringList()> provider)
{
    m_hiddenLeftOutProvider = std::move(provider);
}

void AutotileEngine::queueHiddenLayout(const QString& screenId, int desktop)
{
    TilingStateKey key = currentKeyForScreen(screenId);
    key.desktop = desktop;
    queueHiddenLayout(key);
}

void AutotileEngine::queueHiddenLayout(const TilingStateKey& key)
{
    // Only the host knows the windows that lose their place at the switch.
    if (!m_hiddenLeftOutProvider) {
        return;
    }
    if (m_queuedHiddenLayouts.isEmpty()) {
        QMetaObject::invokeMethod(this, &AutotileEngine::sendHiddenLayouts, Qt::QueuedConnection);
    }
    m_queuedHiddenLayouts.insert(key);
}

void AutotileEngine::sendHiddenLayouts()
{
    const QSet<TilingStateKey> keys = std::exchange(m_queuedHiddenLayouts, {});
    if (keys.isEmpty() || !m_hiddenLeftOutProvider) {
        return;
    }
    // A copy, because the host can end the function while it runs.
    const auto provider = m_hiddenLeftOutProvider;
    QStringList leftOut = provider();
    for (QString& windowId : leftOut) {
        windowId = canonicalizeForLookup(windowId);
    }
    for (const TilingStateKey& key : keys) {
        sendHiddenLayout(key, leftOut);
    }
}

void AutotileEngine::sendHiddenLayout(const TilingStateKey& key, const QStringList& leftOut)
{
    const TilingStateKey inView = currentKeyForScreen(key.screenId);
    // A pinned screen shows the pinned desktop on every desktop.
    if (key == inView || m_context.stickyPinnedDesktop(key.screenId) > 0 || !contextRunsAutotile(key)) {
        return;
    }
    const PhosphorTiles::TilingState* const held = m_states.stateForKey(key);
    const QRect screen = screenGeometry(key.screenId);
    // Without a layout by its algorithm, nothing is known of the settings of this desktop. The switch lays it out.
    if (!held || !held->layoutSettings() || held->layoutSettings()->algorithmId != held->tuningSource().algorithmId
        || !screen.isValid()) {
        return;
    }
    const PhosphorTiles::LayoutSettings settings = *held->layoutSettings();
    const std::unique_ptr<PhosphorTiles::TilingState> state = held->clone();
    for (const QString& windowId : leftOut) {
        state->setFloating(windowId, true);
    }
    // As in retileScreen(), the windows that had no room take the free places first.
    int most = std::min(settings.maxWindows, PhosphorTiles::AutotileDefaults::MaxZones);
    if (const auto cap = m_minFitCaps.constFind(key);
        cap != m_minFitCaps.cend() && cap->inputs == minFitInputs(key, *state, minFitSettings(screen, settings))) {
        most = std::min(most, cap->count);
    }
    for (const QString& windowId : state->windowOrder()) {
        if (state->tiledWindowCount() < most && held->isFloating(windowId) && m_overflow.isOverflowIn(windowId, key)
            && !leftOut.contains(windowId)) {
            state->setFloating(windowId, false);
        }
    }
    const std::optional<int> count = calculateLayout(
        *state, screen, settings,
        std::min({state->tiledWindowCount(), settings.maxWindows, PhosphorTiles::AutotileDefaults::MaxZones}),
        QString());
    if (!count) {
        return;
    }

    const PhosphorTiles::TilingAlgorithm* const algorithm = algorithmRegistry()->algorithm(settings.algorithmId);
    const QString stacking = algorithm->producesOverlappingZones() ? algorithm->overlapStacking() : QString();
    const QVector<QRect> zones = state->calculatedZones();
    const QStringList windows = state->tiledWindows();
    const bool monocle = isMonocleLayout(zones, *count);
    QJsonArray entries;
    bool hasMoved = false;
    for (int i = 0; i < *count; ++i) {
        const QString& windowId = windows.at(i);
        // The host still has a window that had no room as a floating one. A window on several desktops has one frame,
        // and only the desktop that shows can choose it.
        if (held->isFloating(windowId) || windowId == m_interactiveDragWindow || isOnSeveralDesktops(windowId)
            || isWindowOnContexts(windowId, {inView})) {
            continue;
        }
        // A window that floated gets its maximize back with its tile, as in applyTiling().
        const bool maximizedToEdges =
            !monocle && (m_maximizedToEdgesWindows.contains(windowId) || m_maximizedBeforeFloat.contains(windowId));
        const QRect rect = maximizedToEdges ? screen : zones.at(i);
        hasMoved |= m_lastAppliedTileRect.value(windowId) != rect;
        m_lastAppliedTileRect.insert(windowId, rect);
        entries.append(tileEntry(windowId, key.screenId, rect, monocle, maximizedToEdges, stacking));
    }
    if (entries.isEmpty()) {
        return;
    }
    qCDebug(PhosphorTileEngine::lcTileEngine)
        << "sendHiddenLayout:" << entries.size() << "tiles on desktop" << key.desktop << "of" << key.screenId;
    Q_EMIT hiddenWindowsTiled(QString::fromUtf8(QJsonDocument(entries).toJson(QJsonDocument::Compact)));
    // The signal of the change can be out already: a retile of the desktop in view sends it at once. Only for a new
    // place, so that a receiver can ask for a layout.
    if (hasMoved) {
        queuePlacementChanged(key.screenId);
    }
}

} // namespace PhosphorTileEngine
