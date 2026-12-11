// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The translations of the QML of the module (PlacementI18n): the context of
// the catalog, the arguments and the plural forms.

#include "qml/placementqmli18n.h"

#include <QCoreApplication>
#include <QTest>
#include <QTranslator>

using PhosphorPlacementSettings::PlacementQmlI18n;

namespace {

// A catalog that translates the strings of one context only. It records the
// context of each lookup.
class ContextTranslator : public QTranslator
{
public:
    QString translate(const char* context, const char* sourceText, const char* disambiguation, int n) const override
    {
        lookups.append(QString::fromLatin1(context));
        if (qstrcmp(context, PlacementQmlI18n::context()) != 0) {
            return QString();
        }
        const QString source = QString::fromUtf8(sourceText);
        if (source == QLatin1String("Save %1")) {
            return QStringLiteral("Sichern %1");
        }
        if (source == QLatin1String("Open") && qstrcmp(disambiguation, "@action:button") == 0) {
            return QStringLiteral("Offen");
        }
        if (source == QLatin1String("%n window")) {
            return n == 1 ? QStringLiteral("%n Fenster (eins)") : QStringLiteral("%n Fenster (viele)");
        }
        return QString();
    }
    bool isEmpty() const override
    {
        return false;
    }

    mutable QStringList lookups;
};

} // namespace

class TestPlacementQmlI18n : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// %1 to %5 take the arguments in order, in one pass, so a value that
    /// holds a marker is not substituted again. A marker with no argument
    /// stays as it is, and the arguments end at the first one that is not
    /// set.
    void arguments_areSubstitutedOnce()
    {
        PlacementQmlI18n i18n;
        QCOMPARE(i18n.i18n(QStringLiteral("%2 of %1"), 3, 7), QStringLiteral("7 of 3"));
        QCOMPARE(i18n.i18n(QStringLiteral("%1 and %2"), QStringLiteral("%2"), QStringLiteral("b")),
                 QStringLiteral("%2 and b"));
        QCOMPARE(i18n.i18n(QStringLiteral("%1 %2 %3 %4 %5"), 1, 2, 3, 4, 5), QStringLiteral("1 2 3 4 5"));
        QCOMPARE(i18n.i18n(QStringLiteral("%1 and %3"), QStringLiteral("a")), QStringLiteral("a and %3"));
        QCOMPARE(i18n.i18n(QStringLiteral("100%")), QStringLiteral("100%"));
        // An argument that is not set ends the list, so the later ones do
        // not move into its place.
        QCOMPARE(i18n.i18n(QStringLiteral("%1 of %2"), QVariant(), 5), QStringLiteral("%1 of %2"));
        QCOMPARE(i18n.i18nc(QStringLiteral("@info"), QStringLiteral("%1%"), 50), QStringLiteral("50%"));
    }

    /// The strings go through the catalog in the context of the module, also
    /// with a disambiguation.
    void lookups_useTheContextOfTheModule()
    {
        ContextTranslator translator;
        QVERIFY(QCoreApplication::installTranslator(&translator));
        PlacementQmlI18n i18n;
        QCOMPARE(i18n.i18n(QStringLiteral("Save %1"), QStringLiteral("x")), QStringLiteral("Sichern x"));
        QCOMPARE(i18n.i18nc(QStringLiteral("@action:button"), QStringLiteral("Open")), QStringLiteral("Offen"));
        QCOMPARE(i18n.i18nc(QStringLiteral("@title"), QStringLiteral("Open")), QStringLiteral("Open"));
        QVERIFY(!translator.lookups.isEmpty());
        for (const QString& context : std::as_const(translator.lookups)) {
            QCOMPARE(context, QLatin1String(PlacementQmlI18n::context()));
        }
        QCoreApplication::removeTranslator(&translator);
    }

    /// Without a translation, the count chooses the singular or the plural
    /// text, and %n takes the count.
    void plural_withoutACatalogChoosesTheForm()
    {
        PlacementQmlI18n i18n;
        QCOMPARE(i18n.i18np(QStringLiteral("%n item"), QStringLiteral("%n items"), 1), QStringLiteral("1 item"));
        QCOMPARE(i18n.i18np(QStringLiteral("%n item"), QStringLiteral("%n items"), 0), QStringLiteral("0 items"));
        QCOMPARE(i18n.i18np(QStringLiteral("%n item"), QStringLiteral("%n items"), 4), QStringLiteral("4 items"));
        QCOMPARE(i18n.i18ncp(QStringLiteral("@info"), QStringLiteral("One"), QStringLiteral("%n"), 2),
                 QStringLiteral("2"));
    }

    /// With a translation, the catalog chooses the form for the count.
    void plural_withACatalogUsesItsForms()
    {
        ContextTranslator translator;
        QVERIFY(QCoreApplication::installTranslator(&translator));
        PlacementQmlI18n i18n;
        QCOMPARE(i18n.i18np(QStringLiteral("%n window"), QStringLiteral("%n windows"), 1),
                 QStringLiteral("1 Fenster (eins)"));
        QCOMPARE(i18n.i18np(QStringLiteral("%n window"), QStringLiteral("%n windows"), 3),
                 QStringLiteral("3 Fenster (viele)"));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_GUILESS_MAIN(TestPlacementQmlI18n)
#include "test_placement_qml_i18n.moc"
