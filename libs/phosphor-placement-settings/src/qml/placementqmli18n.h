// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariant>
#include <qqmlintegration.h>

namespace PhosphorPlacementSettings {

/**
 * The translations of the QML of the module, as the QML singleton
 * `PlacementI18n`. A page calls `PlacementI18n.i18n("Text %1", value)`, and the
 * text goes through QCoreApplication::translate() in the context
 * "PhosphorPlacementSettings", the context of the C++ strings of the module
 * (placementi18n.h). Thus the module has one catalog in every host, and a
 * host's own i18n() context does not change the strings of the module.
 *
 * %1 to %5 take the arguments in order. The arguments end at the first one
 * that is not set (undefined from QML), so a later argument never moves into
 * the place of an earlier one, and its marker stays in the text. The plural
 * forms replace %n with the count, and use the plain singular or plural text
 * while the catalog has no translation of the singular.
 */
class PlacementQmlI18n : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(PlacementI18n)
    QML_SINGLETON

public:
    explicit PlacementQmlI18n(QObject* parent = nullptr);

    /// The translation context of the strings of the module.
    static const char* context();

    Q_INVOKABLE QString i18n(const QString& text, const QVariant& a1 = QVariant(), const QVariant& a2 = QVariant(),
                             const QVariant& a3 = QVariant(), const QVariant& a4 = QVariant(),
                             const QVariant& a5 = QVariant()) const;
    Q_INVOKABLE QString i18nc(const QString& disambiguation, const QString& text, const QVariant& a1 = QVariant(),
                              const QVariant& a2 = QVariant(), const QVariant& a3 = QVariant(),
                              const QVariant& a4 = QVariant(), const QVariant& a5 = QVariant()) const;
    Q_INVOKABLE QString i18np(const QString& singular, const QString& plural, int n) const;
    Q_INVOKABLE QString i18ncp(const QString& disambiguation, const QString& singular, const QString& plural,
                               int n) const;

private:
    static QString substituteArgs(const QString& text, const QVariantList& args);
    static QString plural(const QByteArray& disambiguation, const QString& singular, const QString& plural, int n);
};

} // namespace PhosphorPlacementSettings
