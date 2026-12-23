// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "runtime/overlay/appentry.h"

#include <PhosphorIdentity/WindowId.h>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QIcon>
#include <QLocale>
#include <QStandardPaths>

namespace PhosphorEngineRuntime {

namespace {

QString desktopFileFor(const QString& appId)
{
    // An id comes from the window, so it can hold anything. A separator would
    // name a file outside the applications folder.
    if (appId.isEmpty() || appId.contains(QLatin1Char('/'))) {
        return {};
    }
    for (const QString& id : {appId, appId.toLower()}) {
        const QString path =
            QStandardPaths::locate(QStandardPaths::ApplicationsLocation, id + QStringLiteral(".desktop"));
        if (!path.isEmpty()) {
            return path;
        }
    }
    return {};
}

/// The Name and Icon keys of the main group of @p path. The group ends at the
/// next header, because the group of an action also has a Name.
QHash<QString, QString> mainKeys(const QString& path)
{
    QHash<QString, QString> keys;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return keys;
    }
    bool inMainGroup = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith(QLatin1Char('['))) {
            if (inMainGroup) {
                break;
            }
            inMainGroup = line == QLatin1String("[Desktop Entry]");
            continue;
        }
        const qsizetype split = line.indexOf(QLatin1Char('='));
        if (!inMainGroup || split <= 0) {
            continue;
        }
        const QString key = line.left(split).trimmed();
        if (key == QLatin1String("Icon") || key.startsWith(QLatin1String("Name"))) {
            keys.insert(key, line.mid(split + 1).trimmed());
        }
    }
    return keys;
}

} // namespace

AppEntry appEntryFor(const QString& appId)
{
    const QString shortName = PhosphorIdentity::WindowId::deriveShortName(appId);
    const QHash<QString, QString> keys = mainKeys(desktopFileFor(appId));

    AppEntry entry;
    // The languages of the user in their order. A desktop entry writes
    // "pt_BR", and Qt writes "pt-BR".
    const QStringList languages = QLocale().uiLanguages();
    for (QString language : languages) {
        entry.name = keys.value(QStringLiteral("Name[%1]").arg(language.replace(QLatin1Char('-'), QLatin1Char('_'))));
        // The plain name is in English, so it comes before the next language.
        if (entry.name.isEmpty() && language == QLatin1String("en")) {
            entry.name = keys.value(QStringLiteral("Name"));
        }
        if (!entry.name.isEmpty()) {
            break;
        }
    }
    if (entry.name.isEmpty()) {
        entry.name = keys.value(QStringLiteral("Name"));
    }
    if (entry.name.isEmpty()) {
        entry.name = shortName;
    }

    const QString icon = keys.value(QStringLiteral("Icon"));
    if (QDir::isAbsolutePath(icon)) {
        if (QFile::exists(icon)) {
            entry.iconPath = icon;
            return entry;
        }
    }
    for (const QString& name : {icon, appId, shortName, shortName.toLower()}) {
        if (!name.isEmpty() && !QDir::isAbsolutePath(name) && QIcon::hasThemeIcon(name)) {
            entry.iconName = name;
            return entry;
        }
    }
    entry.iconName = QStringLiteral("application-x-executable");
    return entry;
}

} // namespace PhosphorEngineRuntime
