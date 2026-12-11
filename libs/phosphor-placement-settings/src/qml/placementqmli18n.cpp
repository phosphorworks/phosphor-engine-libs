// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "qml/placementqmli18n.h"

#include <QCoreApplication>

namespace PhosphorPlacementSettings {

PlacementQmlI18n::PlacementQmlI18n(QObject* parent)
    : QObject(parent)
{
}

const char* PlacementQmlI18n::context()
{
    return "PhosphorPlacementSettings";
}

QString PlacementQmlI18n::substituteArgs(const QString& text, const QVariantList& args)
{
    QStringList values;
    for (const QVariant& arg : args) {
        if (!arg.isValid()) {
            break;
        }
        values.append(arg.toString());
    }
    // One pass, so a value that holds "%2" is not substituted again.
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('%') && i + 1 < text.size()) {
            const QChar next = text.at(i + 1);
            if (next >= u'1' && next <= u'5') {
                const int digit = next.unicode() - u'0';
                if (digit <= values.size()) {
                    out += values.at(digit - 1);
                    ++i;
                    continue;
                }
            }
        }
        out += c;
    }
    return out;
}

QString PlacementQmlI18n::plural(const QByteArray& disambiguation, const QString& singular, const QString& pluralText,
                                 int nRaw)
{
    const int n = qMax(0, nRaw);
    const QByteArray key = singular.toUtf8();
    const char* const comment = disambiguation.isEmpty() ? nullptr : disambiguation.constData();
    const QString probe = QCoreApplication::translate(context(), key.constData(), comment);
    QString result;
    if (probe == singular) {
        // No translation: the catalog cannot choose the form, so choose it here.
        result = (n == 1) ? singular : pluralText;
    } else {
        result = QCoreApplication::translate(context(), key.constData(), comment, n);
    }
    result.replace(QLatin1String("%n"), QString::number(n));
    return result;
}

QString PlacementQmlI18n::i18n(const QString& text, const QVariant& a1, const QVariant& a2, const QVariant& a3,
                               const QVariant& a4, const QVariant& a5) const
{
    const QString translated = QCoreApplication::translate(context(), text.toUtf8().constData());
    return substituteArgs(translated, {a1, a2, a3, a4, a5});
}

QString PlacementQmlI18n::i18nc(const QString& disambiguation, const QString& text, const QVariant& a1,
                                const QVariant& a2, const QVariant& a3, const QVariant& a4, const QVariant& a5) const
{
    const QString translated =
        QCoreApplication::translate(context(), text.toUtf8().constData(), disambiguation.toUtf8().constData());
    return substituteArgs(translated, {a1, a2, a3, a4, a5});
}

QString PlacementQmlI18n::i18np(const QString& singular, const QString& pluralText, int n) const
{
    return plural(QByteArray(), singular, pluralText, n);
}

QString PlacementQmlI18n::i18ncp(const QString& disambiguation, const QString& singular, const QString& pluralText,
                                 int n) const
{
    return plural(disambiguation.toUtf8(), singular, pluralText, n);
}

} // namespace PhosphorPlacementSettings
