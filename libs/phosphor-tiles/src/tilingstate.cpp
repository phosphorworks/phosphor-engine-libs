// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/TilingState.h>

namespace PhosphorTiles {

TilingState::TilingState(const QString& screenId, QObject* parent)
    : QObject(parent)
    , m_store(screenId)
{
}

TilingState::~TilingState() = default;

std::unique_ptr<TilingState> TilingState::clone() const
{
    auto copy = std::make_unique<TilingState>(m_store.screenId());
    copy->m_store = m_store.clone();
    copy->m_tuningSource = m_tuningSource;
    copy->m_layoutSettings = m_layoutSettings;
    return copy;
}

const TilingStateStore& TilingState::store() const noexcept
{
    return m_store;
}

QString TilingState::screenId() const
{
    return m_store.screenId();
}

void TilingState::setScreenId(const QString& screenId)
{
    if (m_store.setScreenId(screenId)) {
        Q_EMIT screenIdChanged();
    }
}

// ── Window Order Management ──────────────────────────────────────────────────

int TilingState::windowCount() const
{
    return m_store.windowCount();
}

int TilingState::tiledWindowCount() const
{
    return m_store.tiledWindowCount();
}

QStringList TilingState::windowOrder() const
{
    return m_store.windowOrder();
}

QStringList TilingState::tiledWindows() const
{
    return m_store.tiledWindows();
}

bool TilingState::addWindow(const QString& windowId, int position)
{
    if (!m_store.addWindow(windowId, position)) {
        return false;
    }
    Q_EMIT windowCountChanged();
    notifyStateChanged();
    return true;
}

bool TilingState::removeWindow(const QString& windowId)
{
    const auto res = m_store.removeWindow(windowId);
    if (!res.removed) {
        return false;
    }
    if (res.wasFloating) {
        Q_EMIT floatingChanged(windowId, false);
    }
    if (res.focusCleared) {
        Q_EMIT focusedWindowChanged();
    }
    Q_EMIT windowCountChanged();
    notifyStateChanged();
    return true;
}

bool TilingState::moveWindow(int fromIndex, int toIndex)
{
    const auto res = m_store.moveWindow(fromIndex, toIndex);
    if (!res.ok) {
        return false;
    }
    emitOrderMutationSignals(res);
    return true;
}

bool TilingState::swapWindows(int index1, int index2)
{
    const auto res = m_store.swapWindows(index1, index2);
    if (!res.ok) {
        return false;
    }
    emitOrderMutationSignals(res);
    return true;
}

bool TilingState::swapWindowsById(const QString& windowId1, const QString& windowId2)
{
    const auto res = m_store.swapWindowsById(windowId1, windowId2);
    if (!res.ok) {
        return false;
    }
    emitOrderMutationSignals(res);
    return true;
}

int TilingState::windowIndex(const QString& windowId) const
{
    return m_store.windowIndex(windowId);
}

bool TilingState::containsWindow(const QString& windowId) const
{
    return m_store.containsWindow(windowId);
}

// ── Master Management ────────────────────────────────────────────────────────

int TilingState::masterCount() const
{
    return m_store.masterCount();
}

void TilingState::setMasterCount(int count)
{
    if (m_store.setMasterCount(count)) {
        Q_EMIT masterCountChanged();
        notifyStateChanged();
    }
}

bool TilingState::isMaster(const QString& windowId) const
{
    return m_store.isMaster(windowId);
}

QStringList TilingState::masterWindows() const
{
    return m_store.masterWindows();
}

QStringList TilingState::stackWindows() const
{
    return m_store.stackWindows();
}

bool TilingState::promoteToMaster(const QString& windowId)
{
    const auto res = m_store.promoteToMaster(windowId);
    if (!res.ok) {
        return false;
    }
    emitOrderMutationSignals(res);
    return true;
}

bool TilingState::moveToFront(const QString& windowId)
{
    return promoteToMaster(windowId);
}

bool TilingState::insertAfterFocused(const QString& windowId)
{
    if (!m_store.insertAfterFocused(windowId)) {
        return false;
    }
    Q_EMIT windowCountChanged();
    notifyStateChanged();
    return true;
}

bool TilingState::moveToPosition(const QString& windowId, int position)
{
    const auto res = m_store.moveToPosition(windowId, position);
    if (!res.ok) {
        return false;
    }
    emitOrderMutationSignals(res);
    return true;
}

int TilingState::windowPosition(const QString& windowId) const
{
    return m_store.windowIndex(windowId);
}

int TilingState::tiledWindowIndex(const QString& windowId) const
{
    return m_store.tiledWindowIndex(windowId);
}

bool TilingState::moveToTiledPosition(const QString& windowId, int tiledPosition)
{
    const auto res = m_store.moveToTiledPosition(windowId, tiledPosition);
    if (!res.ok) {
        return false;
    }
    emitOrderMutationSignals(res);
    return true;
}

bool TilingState::rotateWindows(bool clockwise)
{
    const auto res = m_store.rotateWindows(clockwise);
    if (!res.ok) {
        return false;
    }
    emitOrderMutationSignals(res);
    return true;
}

// ── Split Ratio ──────────────────────────────────────────────────────────────

qreal TilingState::splitRatio() const
{
    return m_store.splitRatio();
}

void TilingState::setSplitRatio(qreal ratio)
{
    if (m_store.setSplitRatio(ratio)) {
        Q_EMIT splitRatioChanged();
        notifyStateChanged();
    }
}

void TilingState::increaseSplitRatio(qreal delta)
{
    setSplitRatio(m_store.splitRatio() + delta);
}

void TilingState::decreaseSplitRatio(qreal delta)
{
    setSplitRatio(m_store.splitRatio() - delta);
}

// ── Per-Window Floating State ────────────────────────────────────────────────

bool TilingState::isFloating(const QString& windowId) const
{
    return m_store.isFloating(windowId);
}

void TilingState::setFloating(const QString& windowId, bool floating)
{
    const auto res = m_store.setFloating(windowId, floating);
    if (!res.changed) {
        return;
    }
    if (res.focusCleared) {
        Q_EMIT focusedWindowChanged();
    }
    if (res.truncated) {
        Q_EMIT windowCountChanged();
        Q_EMIT windowOrderChanged();
    }
    Q_EMIT floatingChanged(windowId, floating);
    Q_EMIT windowCountChanged();
    notifyStateChanged();
}

void TilingState::markEngineFloat(const QString& windowId)
{
    m_store.markEngineFloat(windowId);
}

void TilingState::markUserFloat(const QString& windowId)
{
    m_store.markUserFloat(windowId);
}

bool TilingState::isEngineFloat(const QString& windowId) const
{
    return m_store.isEngineFloat(windowId);
}

QStringList TilingState::floatingWindows() const
{
    return m_store.floatingWindows();
}

// ── IPlacementState ──────────────────────────────────────────────────────────

QStringList TilingState::managedWindows() const
{
    return m_store.windowOrder();
}

QString TilingState::placementIdForWindow(const QString& windowId) const
{
    const int idx = m_store.tiledWindowIndex(windowId);
    if (idx < 0) {
        return {};
    }
    return QString::number(idx);
}

// ── Focus Tracking ───────────────────────────────────────────────────────────

QString TilingState::focusedWindow() const
{
    return m_store.focusedWindow();
}

void TilingState::setFocusedWindow(const QString& windowId)
{
    if (m_store.setFocusedWindow(windowId)) {
        Q_EMIT focusedWindowChanged();
    }
}

QString TilingState::lastTiledFocus() const
{
    return m_store.lastTiledFocus();
}

QString TilingState::lastFloatingFocus() const
{
    return m_store.lastFloatingFocus();
}

bool TilingState::floatingHasFocus() const
{
    return m_store.floatingHasFocus();
}

int TilingState::focusedTiledIndex() const
{
    return m_store.focusedTiledIndex();
}

void TilingState::notifyStateChanged()
{
    Q_EMIT stateChanged();
}

void TilingState::emitOrderMutationSignals(const TilingStateStore::OrderMutationResult& result)
{
    if (!result.changed) {
        return;
    }
    if (result.focusCleared) {
        Q_EMIT focusedWindowChanged();
    }
    if (result.truncated) {
        Q_EMIT windowCountChanged();
    }
    Q_EMIT windowOrderChanged();
    notifyStateChanged();
}

} // namespace PhosphorTiles
