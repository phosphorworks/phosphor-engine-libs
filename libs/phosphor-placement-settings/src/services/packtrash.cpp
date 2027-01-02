// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "packtrash.h"

#include "placementi18n.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include <PhosphorFsLoader/FileLimits.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <ranges>

namespace PhosphorPlacementSettings::PackTrash {

using PhosphorEngineRuntime::lcConfig;

namespace {

/// The place of @p folder in the real folder above it. Empty when its name
/// names no entry of that folder.
QString placeOf(const QString& folder)
{
    if (folder.isEmpty() || QDir::isRelativePath(folder)) {
        return {};
    }
    QString path = folder;
    while (path.size() > 1 && path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
    const QString name = path.mid(slash + 1);
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..")) {
        return {};
    }
    const QString parent = QFileInfo(path.left(qMax<qsizetype>(slash, 1))).canonicalFilePath();
    return parent.isEmpty() ? QString() : parent + QLatin1Char('/') + name;
}

struct Identity
{
    QString id;
    QString name;
};

/// What the metadata of a pack says. Nothing for a folder that the registry
/// does not load. A registry does not read a larger file.
std::optional<Identity> identityOf(const QString& place, bool isOverlay)
{
    QFile metadata(place + QStringLiteral("/metadata.json"));
    // The open of a pipe would wait for its other end.
    if (!QFileInfo(metadata).isFile() || metadata.size() > PhosphorFsLoader::kMaxJsonFileBytes
        || !metadata.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QJsonObject json = QJsonDocument::fromJson(metadata.readAll()).object();
    QString id = json.value(QLatin1String("id")).toString();
    if (id.isEmpty() && isOverlay) {
        id = QFileInfo(place).fileName();
    }
    if (id.isEmpty()) {
        return std::nullopt;
    }
    if (isOverlay) {
        const QString shader = json.value(QLatin1String("fragmentShader")).toString(QStringLiteral("effect.frag"));
        if (!QFileInfo(place + QLatin1Char('/') + shader).isFile()) {
            return std::nullopt;
        }
    }
    QString name = json.value(QLatin1String("name")).toString();
    if (name.isEmpty()) {
        name = id;
    }
    return Identity{.id = id, .name = name};
}

} // namespace

Result moveToTrash(const QString& packFolder, const QString& userFolder)
{
    const QString place = placeOf(packFolder);
    const QString own = userFolder.isEmpty() ? QString() : QFileInfo(userFolder).canonicalFilePath();
    if (place.isEmpty() || own.isEmpty() || QFileInfo(place).path() != own) {
        qCWarning(lcConfig) << "PackTrash: refusing" << packFolder << "because it is not directly in" << userFolder;
        return Result::NotOwn;
    }
    const QFileInfo info(place);
    if (!info.isDir()) {
        qCWarning(lcConfig) << "PackTrash: refusing" << packFolder << "because it is no folder";
        return Result::NotOwn;
    }
    QFile entry(place);
    if (entry.moveToTrash()) {
        return Result::Success;
    }
    qCWarning(lcConfig) << "PackTrash: could not move" << place << "to the trash:" << entry.errorString();
    // QFile does not tell the cause as a code. A folder that moves changes its
    // entry for the folder above it, so the user must be able to write in it.
    const bool mayMove = QFileInfo(own).isWritable() && (info.isSymLink() || info.isWritable());
    return mayMove ? Result::Failed : Result::NoPermission;
}

QString errorMessage(Result result, const QString& name)
{
    switch (result) {
    case Result::Success:
        return {};
    case Result::NoPermission:
        return PlacementI18n::tr("You do not have permission. %1 is not moved to the trash.").arg(name);
    case Result::NotOwn:
    case Result::Failed:
        break;
    }
    return PlacementI18n::tr("An error occurred. %1 is not moved to the trash.").arg(name);
}

std::optional<OtherPack> otherPack(const QString& packFolder, const QString& userFolder, const QStringList& searchPaths,
                                   bool isOverlay)
{
    const QString gone = placeOf(packFolder);
    const std::optional<Identity> identity = gone.isEmpty() ? std::nullopt : identityOf(gone, isOverlay);
    if (!identity) {
        return std::nullopt;
    }
    const QString own = userFolder.isEmpty() ? QString() : QFileInfo(userFolder).canonicalFilePath();
    for (const QString& searchPath : searchPaths | std::views::reverse) {
        const QString root = QFileInfo(searchPath).canonicalFilePath();
        if (root.isEmpty()) {
            continue;
        }
        const QStringList folders = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString& folder : folders) {
            const QString place = root + QLatin1Char('/') + folder;
            if (place == gone) {
                continue;
            }
            const std::optional<Identity> other = identityOf(place, isOverlay);
            if (other && other->id == identity->id) {
                return OtherPack{.name = other->name, .isUserPack = root == own};
            }
        }
    }
    return std::nullopt;
}

} // namespace PhosphorPlacementSettings::PackTrash
