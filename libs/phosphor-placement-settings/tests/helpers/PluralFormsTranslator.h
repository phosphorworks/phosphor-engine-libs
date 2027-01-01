// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QString>
#include <QTranslator>

/// A catalog with one form for 2 to 4 and another form for every other number.
/// It translates the texts of one context that hold %n: "%n zones" becomes
/// "few: %n zones" or "many: %n zones". As in a real catalog, a lookup without
/// a count gives the first form. A text that gets its number in another way,
/// such as "%1 zones", keeps its source text.
class PluralFormsTranslator : public QTranslator
{
public:
    explicit PluralFormsTranslator(const char* context)
        : m_context(context)
    {
    }

    QString translate(const char* context, const char* sourceText, const char* disambiguation, int n) const override
    {
        Q_UNUSED(disambiguation)
        const QString source = QString::fromUtf8(sourceText);
        if (qstrcmp(context, m_context) != 0 || !source.contains(QLatin1String("%n"))) {
            return QString();
        }
        return (n < 0 || (n >= 2 && n <= 4) ? QStringLiteral("few: ") : QStringLiteral("many: ")) + source;
    }

    bool isEmpty() const override
    {
        return false;
    }

private:
    const char* m_context;
};
