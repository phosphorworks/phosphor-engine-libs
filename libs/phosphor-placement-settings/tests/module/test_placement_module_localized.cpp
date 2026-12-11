// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The metadata that the plugin embeds carries the translations of the
// catalogs that the host gives (PHOSPHOR_PLACEMENT_SETTINGS_MODULE_TS_FILES).
// The tests of this repository give the fixture catalog
// data/control-module-placement_de.ts, with an unfinished translation of
// "Overview" and finished ones of "Rules" and the keyword "rule".

#include <PhosphorControl/ModuleMetadata.h>

#include <QJsonObject>
#include <QLocale>
#include <QPluginLoader>
#include <QTest>

using PhosphorControl::ModuleMetadata;

class TestPlacementModuleLocalized : public QObject
{
    Q_OBJECT

private:
    static QJsonObject embeddedMetadata()
    {
        // Reads the metadata section of the file. The library is not loaded.
        const QPluginLoader loader(QStringLiteral(P_MODULE_PLUGIN));
        return loader.metaData().value(QLatin1String("MetaData")).toObject();
    }

    static QString pageName(const ModuleMetadata& metadata, const QString& id)
    {
        const auto* page = metadata.page(id);
        return page != nullptr ? page->name : QString();
    }

private Q_SLOTS:
    void metadata_takesTheTranslationsOfTheCatalogs()
    {
        const QJsonObject json = embeddedMetadata();
        QVERIFY(!json.isEmpty());

        QStringList errors;
        const ModuleMetadata german = ModuleMetadata::parse(json, QLocale(QLocale::German, QLocale::Germany), &errors);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));
        // UNFINISHED: the unfinished translation counts too.
        QCOMPARE(pageName(german, QStringLiteral("overview")), QStringLiteral("Übersicht"));
        QCOMPARE(pageName(german, QStringLiteral("rules")), QStringLiteral("Regeln"));
        // The keywords of a page are translated too.
        const auto* rules = german.page(QStringLiteral("rules"));
        QVERIFY(rules != nullptr);
        QVERIFY2(rules->keywords.contains(QStringLiteral("Regel")), qPrintable(rules->keywords.join(QLatin1Char(','))));
        // A string that the catalog does not translate stays in English.
        QCOMPARE(pageName(german, QStringLiteral("profiles")), QStringLiteral("Profiles"));
    }

    void metadata_staysEnglishInAnotherLocale()
    {
        QStringList errors;
        const ModuleMetadata english =
            ModuleMetadata::parse(embeddedMetadata(), QLocale(QLocale::English, QLocale::UnitedStates), &errors);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));
        QCOMPARE(pageName(english, QStringLiteral("overview")), QStringLiteral("Overview"));
        QCOMPARE(pageName(english, QStringLiteral("rules")), QStringLiteral("Rules"));
    }
};

QTEST_GUILESS_MAIN(TestPlacementModuleLocalized)
#include "test_placement_module_localized.moc"
