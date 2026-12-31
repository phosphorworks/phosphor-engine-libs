// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The translations of the QML of the module (PlacementI18n): the context of
// the catalog, the arguments and the plural forms.

#include "qml/placementqmli18n.h"

#include "qmlsource.h"

#include <QCoreApplication>
#include <QDirIterator>
#include <QRegularExpression>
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

    /// The pages leave the choice of the form to i18np(). A choice between a
    /// text for one and a text for many fits only the languages that have two
    /// forms.
    void pages_leaveTheFormToTheCatalog()
    {
        // `count === 1 ? PlacementI18n.i18n("1 zone") : ...`, the same as an
        // `if` with a return, and `count > 1 ? ... : PlacementI18n.i18n("1 zone")`,
        // also with i18nc() and parentheses. A number that the text only
        // names ("%1", "100") does not count, except after the name of a
        // count. A quote is \x22 here, because moc loses the class with
        // quotes in this raw string.
        static const QString call =
            QStringLiteral(R"(\(?\s*PlacementI18n\.i18nc?\(\s*(?:\x22[^\x22]*\x22\s*,\s*(?=\x22))?+\x22[^\x22]*)");
        static const QString one = call + QStringLiteral(R"((?<![%\d])\b1(?!\d))");
        static const QRegularExpression choice(
            QStringLiteral(
                R"((?:(?:===?|<=)\s*1|\b1\s*===?\s*[\w.]+)\s*\)?\s*(?:\?|\{?\s*return\b)\s*@one)"
                R"(|(?:!==?|>)\s*1\s*\)?\s*\?[^;?]*?:\s*@one)"
                R"(|(?:\bn|[cC]ount|length|cap|limit)\s*(?:===?|!==?|<=|>)\s*1\s*\)?\s*(?:\?|\{?\s*return\b)\s*@call%1)")
                .replace(QLatin1String("@one"), one)
                .replace(QLatin1String("@call"), call));
        QVERIFY2(choice.isValid(), qPrintable(choice.errorString()));
        const QStringList choices{
            QStringLiteral(R"(n === 1 ? PlacementI18n.i18n("1 zone") : x)"),
            QStringLiteral(R"((n === 1) ? PlacementI18n.i18nc("@info (count) label", "In 1 event") : x)"),
            QStringLiteral(R"(1 === n ? PlacementI18n.i18n("1 zone") : x)"),
            QStringLiteral(R"(if (n === 1) return PlacementI18n.i18n("1 zone");)"),
            QStringLiteral(R"(n > 1 ? PlacementI18n.i18n("%1 zones", n) : PlacementI18n.i18n("1 zone"))"),
            QStringLiteral(R"(n !== 1 ? PlacementI18n.i18n("%1 zones", n) : PlacementI18n.i18n("1 zone"))"),
            QStringLiteral(R"(n <= 1 ? PlacementI18n.i18n("1 zone") : x)"),
            QStringLiteral(R"(root._zoneCount === 1 ? PlacementI18n.i18n("%1 zone", n) : x)"),
        };
        for (const QString& text : choices) {
            QVERIFY2(choice.match(text).hasMatch(), qPrintable(text));
        }
        const QStringList others{
            QStringLiteral(R"(mode === 1 ? PlacementI18n.i18n("Quick tiling %1", n) : x)"),
            QStringLiteral(R"(PlacementI18n.i18np("%n zone", "%n zones", n))"),
            QStringLiteral(R"(mode === 1 ? PlacementI18n.i18nc("@info for 1 item", "Foo") : x)"),
        };
        for (const QString& text : others) {
            QVERIFY2(!choice.match(text).hasMatch(), qPrintable(text));
        }

        int files = 0;
        QDirIterator it(QStringLiteral(P_MODULE_QML_DIR), {QStringLiteral("*.qml")}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString source = PlacementTest::stripComments(PlacementTest::readFile(path));
            QVERIFY2(!source.isEmpty(), qPrintable(path));
            ++files;
            const QRegularExpressionMatch match = choice.match(source);
            QVERIFY2(!match.hasMatch(), qPrintable(path + QStringLiteral(": ") + match.captured()));
        }
        QVERIFY(files > 0);
    }
};

QTEST_GUILESS_MAIN(TestPlacementQmlI18n)
#include "test_placement_qml_i18n.moc"
