// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QString>
#include <QStringList>

#include <optional>

namespace PhosphorPlacementSettings {

/// Moves the folder of a shader pack of the user to the trash. Nothing here
/// deletes a file.
namespace PackTrash {

enum class Result {
    Success,
    NotOwn, ///< the folder is not directly in the pack folder of the user
    NoPermission, ///< the user cannot write in the pack folder, or in the pack
    Failed, ///< the trash refused, for example because the disk has none
};

/// Move @p packFolder to the trash. It must be a folder, or a link to one,
/// directly in @p userFolder. A link goes to the trash itself, and its target
/// stays. After a failure, the pack is where it was.
Result moveToTrash(const QString& packFolder, const QString& userFolder);

/// The sentence for the user about a failure. @p name is the name of the pack.
QString errorMessage(Result result, const QString& name);

struct OtherPack
{
    QString name;
    bool isUserPack = false;
};

/// The pack with the same id that the app uses after @p packFolder is gone.
/// Ask before the move, because the id comes from the metadata of the pack.
/// @p searchPaths has the folder with the highest priority last. With
/// @p isOverlay, the rules of the overlay packs apply: a pack without an id has
/// the name of its folder as its id, and a pack without its shader file does
/// not load.
std::optional<OtherPack> otherPack(const QString& packFolder, const QString& userFolder, const QStringList& searchPaths,
                                   bool isOverlay);

} // namespace PackTrash

} // namespace PhosphorPlacementSettings
