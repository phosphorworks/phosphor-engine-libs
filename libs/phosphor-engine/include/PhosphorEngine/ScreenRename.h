// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <optional>
#include <utility>
#include <vector>

namespace PhosphorEngine {

// Helpers that move a store keyed by a screen id to the new id of a renamed
// screen. The identifier of an output flips between its bare and its
// connector-qualified spelling when a monitor of the same model connects or
// leaves. The output stays connected, so its state follows the new id.
//
// Each helper moves the entries of the screen itself and of its virtual
// screens (screenIdAfterRename()). An entry that is already under the new id
// is replaced: the renamed entry belongs to the output that is in use.

/// @p key with its screen renamed, or nullopt when the key is on another screen.
inline std::optional<PlacementStateKey> placementKeyAfterRename(const PlacementStateKey& key, const QString& oldId,
                                                                const QString& newId)
{
    const QString screen = screenIdAfterRename(key.screenId, oldId, newId);
    if (screen.isEmpty()) {
        return std::nullopt;
    }
    return PlacementStateKey{screen, key.desktop, key.activity};
}

/// Renames @p screenId in place. True when it changed.
inline bool renameScreenIdValue(QString& screenId, const QString& oldId, const QString& newId)
{
    const QString renamed = screenIdAfterRename(screenId, oldId, newId);
    if (renamed.isEmpty()) {
        return false;
    }
    screenId = renamed;
    return true;
}

/// Renames the screen of @p key in place. True when it changed.
inline bool renamePlacementKeyValue(PlacementStateKey& key, const QString& oldId, const QString& newId)
{
    return renameScreenIdValue(key.screenId, oldId, newId);
}

/// Moves each entry of a QHash keyed by a screen id. Returns the count moved.
template<typename V>
int renameScreenKeys(QHash<QString, V>& hash, const QString& oldId, const QString& newId)
{
    std::vector<std::pair<QString, V>> moved;
    for (auto it = hash.begin(); it != hash.end();) {
        const QString renamed = screenIdAfterRename(it.key(), oldId, newId);
        if (renamed.isEmpty()) {
            ++it;
            continue;
        }
        moved.emplace_back(renamed, std::move(it.value()));
        it = hash.erase(it);
    }
    for (auto& [key, value] : moved) {
        hash.insert(key, std::move(value));
    }
    return int(moved.size());
}

/// Moves each screen id of a QSet. Returns the count moved.
inline int renameScreenKeys(QSet<QString>& set, const QString& oldId, const QString& newId)
{
    QStringList moved;
    for (auto it = set.begin(); it != set.end();) {
        const QString renamed = screenIdAfterRename(*it, oldId, newId);
        if (renamed.isEmpty()) {
            ++it;
            continue;
        }
        moved.append(renamed);
        it = set.erase(it);
    }
    for (const QString& id : std::as_const(moved)) {
        set.insert(id);
    }
    return int(moved.size());
}

/// Moves each entry of a QHash keyed by a PlacementStateKey. Returns the count moved.
template<typename V>
int renameScreenKeys(QHash<PlacementStateKey, V>& hash, const QString& oldId, const QString& newId)
{
    std::vector<std::pair<PlacementStateKey, V>> moved;
    for (auto it = hash.begin(); it != hash.end();) {
        const std::optional<PlacementStateKey> renamed = placementKeyAfterRename(it.key(), oldId, newId);
        if (!renamed) {
            ++it;
            continue;
        }
        moved.emplace_back(*renamed, std::move(it.value()));
        it = hash.erase(it);
    }
    for (auto& [key, value] : moved) {
        hash.insert(key, std::move(value));
    }
    return int(moved.size());
}

/// Moves each key of a QSet of PlacementStateKey. Returns the count moved.
inline int renameScreenKeys(QSet<PlacementStateKey>& set, const QString& oldId, const QString& newId)
{
    QList<PlacementStateKey> moved;
    for (auto it = set.begin(); it != set.end();) {
        const std::optional<PlacementStateKey> renamed = placementKeyAfterRename(*it, oldId, newId);
        if (!renamed) {
            ++it;
            continue;
        }
        moved.append(*renamed);
        it = set.erase(it);
    }
    for (const PlacementStateKey& key : std::as_const(moved)) {
        set.insert(key);
    }
    return int(moved.size());
}

/// Moves each entry of a std-style map keyed by a PlacementStateKey
/// (std::unordered_map). Returns the count moved.
template<typename Map>
int renameScreenKeysStd(Map& map, const QString& oldId, const QString& newId)
{
    std::vector<std::pair<PlacementStateKey, typename Map::mapped_type>> moved;
    for (auto it = map.begin(); it != map.end();) {
        const std::optional<PlacementStateKey> renamed = placementKeyAfterRename(it->first, oldId, newId);
        if (!renamed) {
            ++it;
            continue;
        }
        moved.emplace_back(*renamed, std::move(it->second));
        it = map.erase(it);
    }
    for (auto& [key, value] : moved) {
        map.insert_or_assign(key, std::move(value));
    }
    return int(moved.size());
}

} // namespace PhosphorEngine
