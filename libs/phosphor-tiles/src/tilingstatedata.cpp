// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/SplitTree.h>
#include "tileslogging.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>

#include <cmath>

namespace PhosphorTiles {

using namespace AutotileDefaults;

namespace {

bool sanitizeScriptValue(QJsonValue& value, int depth, int& keyCount)
{
    if (depth > AutotileDefaults::ScriptStateMaxDepth) {
        return false;
    }
    if (value.isObject()) {
        QJsonObject obj = value.toObject();
        QJsonObject cleaned;
        for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
            if (++keyCount > AutotileDefaults::ScriptStateMaxKeys) {
                break;
            }
            QJsonValue child = it.value();
            if (sanitizeScriptValue(child, depth + 1, keyCount)) {
                cleaned.insert(it.key(), child);
            }
        }
        value = cleaned;
        return true;
    }
    if (value.isArray()) {
        QJsonArray arr = value.toArray();
        QJsonArray cleaned;
        for (QJsonValue child : arr) {
            if (++keyCount > AutotileDefaults::ScriptStateMaxKeys) {
                break;
            }
            if (sanitizeScriptValue(child, depth + 1, keyCount)) {
                cleaned.append(child);
            }
        }
        value = cleaned;
        return true;
    }
    if (value.isDouble()) {
        const double d = value.toDouble();
        if (!std::isfinite(d)) {
            return false;
        }
    }
    return true;
}

} // namespace

QJsonObject TilingState::sanitizeScriptState(const QJsonObject& state)
{
    if (state.isEmpty()) {
        return {};
    }
    QJsonValue root(state);
    int keyCount = 0;
    if (!sanitizeScriptValue(root, 0, keyCount)) {
        return {};
    }
    QJsonObject cleaned = root.toObject();
    if (keyCount > AutotileDefaults::ScriptStateMaxKeys) {
        qCWarning(PhosphorTiles::lcTilesLib)
            << "scriptState exceeds" << AutotileDefaults::ScriptStateMaxKeys << "entries — bag truncated";
    }
    const qsizetype bytes = QJsonDocument(cleaned).toJson(QJsonDocument::Compact).size();
    if (bytes > AutotileDefaults::ScriptStateMaxBytes) {
        qCWarning(PhosphorTiles::lcTilesLib) << "scriptState exceeds" << AutotileDefaults::ScriptStateMaxBytes
                                             << "bytes (" << bytes << ") — dropping bag";
        return {};
    }
    return cleaned;
}

void TilingState::clear()
{
    const auto res = m_store.clear();
    if (!res.changed) {
        return;
    }
    if (res.hadWindows) {
        Q_EMIT windowCountChanged();
        Q_EMIT windowOrderChanged();
    }
    if (res.hadFocused) {
        Q_EMIT focusedWindowChanged();
    }
    if (res.masterCountChanged) {
        Q_EMIT masterCountChanged();
    }
    if (res.splitRatioChanged) {
        Q_EMIT splitRatioChanged();
    }
    notifyStateChanged();
}

// ═══════════════════════════════════════════════════════════════════════════════
// Calculated Zone Storage
// ═══════════════════════════════════════════════════════════════════════════════

void TilingState::setCalculatedZones(const QVector<QRect>& zones)
{
    m_store.setCalculatedZones(zones);
}

QVector<QRect> TilingState::calculatedZones() const
{
    return m_store.calculatedZones();
}

// ═══════════════════════════════════════════════════════════════════════════════
// Split Tree
// ═══════════════════════════════════════════════════════════════════════════════

SplitTree* TilingState::splitTree() const
{
    return m_store.splitTree();
}

void TilingState::setSplitTree(std::unique_ptr<SplitTree> tree)
{
    m_store.setSplitTree(std::move(tree));
}

bool TilingState::screenPortrait() const noexcept
{
    return m_store.screenPortrait();
}

void TilingState::setScreenPortrait(bool portrait)
{
    m_store.setScreenPortrait(portrait);
}

QJsonObject TilingState::scriptState() const
{
    return m_store.scriptState();
}

void TilingState::setScriptState(const QJsonObject& state)
{
    m_store.setScriptState(state);
}

void TilingState::clearSplitTree()
{
    m_store.clearSplitTree();
}

std::unique_ptr<SplitTree> TilingState::takeSplitTree()
{
    return m_store.takeSplitTree();
}

void TilingState::rebuildSplitTree()
{
    const auto res = m_store.rebuildSplitTree();
    if (res.focusCleared) {
        Q_EMIT focusedWindowChanged();
    }
    if (res.truncated) {
        Q_EMIT windowCountChanged();
        Q_EMIT windowOrderChanged();
    }
}

} // namespace PhosphorTiles
