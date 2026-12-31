// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_small_text_font.cpp
 * @brief The small text of the pages uses the font of the application.
 *
 * Every text item takes the UI font family from Metrics.fontUi and a caption
 * or body pixel size from Metrics. No page reads a desktop smallFont token,
 * and the caption size stays smaller than the body text size.
 */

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
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

Style.ApplicationWindow {
    property string uiFamily: Metrics.fontUi
    property int captionSize: Metrics.textCaption
    property int bodySize: Metrics.textBody

    width: 940
    height: 200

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
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void aRuleRowHasTheFontOfTheApplication()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("qrc:/test_small_text_font.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);

        const QString uiFamily = window->property("uiFamily").toString();
        const int captionSize = window->property("captionSize").toInt();
        const int bodySize = window->property("bodySize").toInt();
        QVERIFY(!uiFamily.isEmpty());
        QVERIFY(captionSize > 0);
        QVERIFY(captionSize < bodySize);

        QList<QQuickItem*> texts;
        collectTexts(window->contentItem(), texts);
        int small = 0;
        for (const QQuickItem* const text : std::as_const(texts)) {
            const QFont font = text->property("font").value<QFont>();
            QVERIFY2(font.family() == uiFamily,
                     qPrintable(text->property("text").toString() + QStringLiteral(": ") + font.family()));
            if (font.pixelSize() == captionSize)
                ++small;
        }
        QVERIFY(small > 0);
        QVERIFY(small < texts.size());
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
