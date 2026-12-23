// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_small_text_font.cpp
 * @brief The small text of the pages has the font of the application.
 *
 * Kirigami.Theme.smallFont has the family of the desktop. A text that takes
 * the whole font ignores the font that the host selected, so each text takes
 * only a size, from SmallText. That size is never larger than the normal text,
 * also on a desktop that sets no small font.
 */

#include "helpers/KirigamiGuard.h"
#include "qmlsource.h"

#include <QDirIterator>
#include <QFont>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>

#include <memory>

namespace {

const QByteArray kScene = R"(
import QtQuick
import QtQuick.Controls
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings

ApplicationWindow {
    property real smallSize: SmallText.pointSize
    property real themeSize: Kirigami.Theme.smallFont.pointSize
    property real normalSize: Qt.application.font.pointSize

    width: 940
    height: 200
    font.family: "Test Family"
    font.pointSize: 30

    RuleRow {
        width: parent.width
        ruleId: "rule"
        ruleName: "Steam"
        ruleEnabled: true
        matchSummary: "Window class ends with steam"
        actionSummary: "Excluded from placement"
        conditionCount: 1
        actionCount: 1
        isComposite: false
        validationIssueCount: 0
        inertAnimationActionCount: 0
        priority: 599
        sectionLabel: "Application"
    }
}
)";

void collectTexts(QQuickItem* item, QList<QQuickItem*>& texts)
{
    if (item->inherits("QQuickText") && !item->property("text").toString().isEmpty())
        texts.append(item);
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children)
        collectTexts(child, texts);
}

} // namespace

class TestSmallTextFont : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void aRuleRowHasTheFontOfTheApplication()
    {
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("qrc:/test_small_text_font.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);

        QList<QQuickItem*> texts;
        collectTexts(window->contentItem(), texts);
        int small = 0;
        for (const QQuickItem* const text : std::as_const(texts)) {
            const QFont font = text->property("font").value<QFont>();
            QVERIFY2(font.family() == QLatin1String("Test Family"),
                     qPrintable(text->property("text").toString() + QStringLiteral(": ") + font.family()));
            if (font.pointSizeF() == window->property("smallSize").toReal())
                ++small;
        }
        // A text that sets no size has the 30 points of the window.
        QVERIFY(small > 0);
        QVERIFY(small < texts.size());
        QCOMPARE(window->property("smallSize").toReal(),
                 qMin(window->property("themeSize").toReal(), window->property("normalSize").toReal()));
    }

    void noFontReadsTheSmallFontOfTheDesktop()
    {
        const QRegularExpression smallFont(
            QStringLiteral("Theme\\.smallFont\\b(?!\\.family)|\\bfont\\.family\\s*:[^\\n]*Theme\\.smallFont"));
        QStringList failures;
        int files = 0;
        QDirIterator it(QStringLiteral(P_MODULE_QML_DIR), {QStringLiteral("*.qml"), QStringLiteral("*.js")},
                        QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString text = PlacementTest::readFile(path);
            QVERIFY2(!text.isEmpty(), qPrintable(path));
            ++files;
            if (PlacementTest::stripComments(text).contains(smallFont)
                && it.fileName() != QLatin1String("SmallText.qml"))
                failures.append(path);
        }
        QVERIFY(files > 0);
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestSmallTextFont)
#include "test_small_text_font.moc"
