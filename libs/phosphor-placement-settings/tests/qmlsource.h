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
/// in prose does not count as a use. String literals ("...", '...', `...`) are
/// preserved intact so "//" or "/*" inside strings never truncate or drop code.
inline QString stripComments(const QString& text)
{
    QString out;
    out.reserve(text.size());
    const qsizetype n = text.size();
    qsizetype i = 0;
    while (i < n) {
        const QChar c = text.at(i);
        // Preserve quoted string and template literals with backslash escapes.
        if (c == QLatin1Char('"') || c == QLatin1Char('\'') || c == QLatin1Char('`')) {
            const QChar quote = c;
            out.append(c);
            ++i;
            while (i < n) {
                const QChar sc = text.at(i);
                out.append(sc);
                ++i;
                if (sc == QLatin1Char('\\') && i < n) {
                    out.append(text.at(i));
                    ++i;
                } else if (sc == quote || (quote != QLatin1Char('`') && sc == QLatin1Char('\n'))) {
                    break;
                }
            }
            continue;
        }
        // Line comment: replace up to (not including) newline with a space.
        if (c == QLatin1Char('/') && i + 1 < n && text.at(i + 1) == QLatin1Char('/')) {
            out.append(QLatin1Char(' '));
            i += 2;
            while (i < n && text.at(i) != QLatin1Char('\n')) {
                ++i;
            }
            continue;
        }
        // Block comment: replace with space/newlines so line structure holds.
        if (c == QLatin1Char('/') && i + 1 < n && text.at(i + 1) == QLatin1Char('*')) {
            out.append(QLatin1Char(' '));
            i += 2;
            while (i < n) {
                if (text.at(i) == QLatin1Char('*') && i + 1 < n && text.at(i + 1) == QLatin1Char('/')) {
                    i += 2;
                    break;
                }
                if (text.at(i) == QLatin1Char('\n')) {
                    out.append(QLatin1Char('\n'));
                }
                ++i;
            }
            continue;
        }
        out.append(c);
        ++i;
    }
    return out;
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
