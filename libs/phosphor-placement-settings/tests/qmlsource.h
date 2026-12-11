// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QFile>
#include <QRegularExpression>
#include <QString>

/// The sources of the module, as the tests that parse its QML read them.
namespace PlacementTest {

/// The text of the file at @p path. Empty when the file cannot be read.
inline QString readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    return QString::fromUtf8(file.readAll());
}

/// The text of the file at @p relativePath under the directory of the module
/// (for example "qml/GeneralPage.qml"). Empty when the file cannot be read.
inline QString readModuleFile(const QString& relativePath)
{
    return readFile(QStringLiteral(P_MODULE_DIR "/") + relativePath);
}

/// @p text without its block and line comments, so that a name that is only
/// in prose does not count as a use. A "//" after a colon or a quote is part
/// of a URL or a string and stays.
inline QString stripComments(QString text)
{
    static const QRegularExpression block(QStringLiteral("/\\*.*?\\*/"),
                                          QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression line(QStringLiteral("(?<![:\"'])//[^\\n]*"));
    return text.remove(block).remove(line);
}

/// Whether the code of @p text reads `values.<anchor>`. A longer name that
/// starts with @p anchor does not match, and comments do not count.
inline bool readsValue(const QString& text, const QString& anchor)
{
    const QRegularExpression pattern(QStringLiteral("\\bvalues\\.%1\\b").arg(QRegularExpression::escape(anchor)));
    return stripComments(text).contains(pattern);
}

/// Whether the code of @p text binds the setting @p anchor: as a quoted key
/// (`anchor: "name"`, `settingKey: "name"`, a key of a map) or as
/// `values.name`. Comments do not count, and `values.name` does not match a
/// longer name that starts with it.
inline bool bindsAnchor(const QString& text, const QString& anchor)
{
    return stripComments(text).contains(QLatin1Char('"') + anchor + QLatin1Char('"')) || readsValue(text, anchor);
}

/// Whether the code of @p text has a card or row with the search anchor
/// @p section.
inline bool hasSearchAnchor(const QString& text, const QString& section)
{
    return stripComments(text).contains(QStringLiteral("searchAnchor: \"%1\"").arg(section));
}

} // namespace PlacementTest
