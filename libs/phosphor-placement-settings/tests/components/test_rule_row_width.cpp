// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_rule_row_width.cpp
 * @brief A rule row keeps each text and each control inside its own width.
 *
 * The row enables drag reordering (`reorderingEnabled: true`) and shows the
 * composite, warning, and inert badges. The test checks 220 px, 280 px, and
 * 620 px widths. At each width, the title and action summary elide so no text
 * or control reaches past the row edges.
 *
 * The match view also keeps a long value inside its width. The value pill of a
 * condition elides when the view is narrow.
 */

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>
#include <QtMath>

#include <memory>

namespace {

const QByteArray kScene = R"(
import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

Window {
    width: 940
    height: 200

    RuleRow {
        objectName: "row"
        width: parent.width
        ruleId: "rule"
        ruleName: "Steam notifications and dialogs"
        ruleEnabled: true
        matchSummary: "Window class ends with steam and any of 3 conditions"
        actionSummary: "Excluded from placement and decorations"
        conditionCount: 2
        actionCount: 1
        isComposite: true
        validationIssueCount: 1
        inertAnimationActionCount: 1
        priority: 599
        reorderingEnabled: true
    }
}
)";

const QByteArray kMatchScene = R"(
import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

Window {
    readonly property real unitStep: Metrics.space16

    width: 940
    height: 300

    MatchExpressionView {
        objectName: "view"
        width: parent.width
        controller: QtObject {
            property var zoneMatchOptions: []
            function operatorsForField(field) {
                return [{ "wire": "equals", "label": "is" }];
            }
        }
        matchFieldOptions: [
            { "wire": "appId", "label": "Application ID", "value": 1 },
            { "wire": "isFullscreen", "label": "Fullscreen", "value": 2 }
        ]
        matchJson: ({
                "all": [
                    { "field": "appId", "op": "equals", "value": "org.freedesktop.impl.portal.desktop.kde" },
                    { "field": "isFullscreen", "op": "equals", "value": true }
                ]
            })
    }
}
)";

/// The first visible text item below @p item whose text is @p text.
QQuickItem* findText(QQuickItem* item, const QString& text)
{
    if (item->inherits("QQuickText") && item->property("text").toString() == text) {
        return item;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = findText(child, text)) {
            return found;
        }
    }
    return nullptr;
}

/// Records each visible text and control below @p item that reaches past
/// [@p left, @p right], in scene coordinates.
void checkOverflow(QQuickItem* item, qreal left, qreal right, QStringList& failures)
{
    if (!item->isVisible() || item->opacity() <= 0.0) {
        return;
    }
    const QRectF rect = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    const bool checked = item->inherits("QQuickText") || item->inherits("QQuickControl");
    if (checked && rect.width() > 0.0 && (rect.right() > right + 0.5 || rect.left() < left - 0.5)) {
        failures.append(
            QStringLiteral("%1 \"%2\" spans x %3 to %4, past %5 to %6")
                .arg(QString::fromLatin1(item->metaObject()->className()), item->property("text").toString())
                .arg(rect.left())
                .arg(rect.right())
                .arg(left)
                .arg(right));
        return;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        checkOverflow(child, left, right, failures);
    }
}

} // namespace

class TestRuleRowWidth : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+")));
    }

    void everyPartStaysInsideTheRow_data()
    {
        QTest::addColumn<int>("width");
        QTest::newRow("narrow sidebar") << 220;
        QTest::newRow("standard sidebar") << 280;
        QTest::newRow("wide single column") << 620;
    }

    void everyPartStaysInsideTheRow()
    {
        QFETCH(int, width);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("file:///test_rule_row_width/Scene.qml")));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* const row = root->findChild<QQuickItem*>(QStringLiteral("row"));
        QVERIFY(row);
        QVERIFY(waitForFrame(window));

        QQuickItem* const name = findText(row, QStringLiteral("Steam notifications and dialogs"));
        QVERIFY(name);
        QQuickItem* const subtitle = findText(row, QStringLiteral("Excluded from placement and decorations"));
        QVERIFY(subtitle);

        window->setWidth(width);
        QTRY_COMPARE(row->width(), qreal(width));
        QVERIFY(waitForFrame(window));

        const qreal left = row->property("leftPadding").toReal();
        const qreal right = width - row->property("rightPadding").toReal();
        QStringList failures;
        const QList<QQuickItem*> parts = row->childItems();
        for (QQuickItem* part : parts) {
            checkOverflow(part, left, right, failures);
        }
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));
    }

    void matchValueStaysInsideTheView_data()
    {
        // The width of the view. A wide view has space for the value, and
        // the value must not elide. A narrow view leaves the value pill less
        // than its text needs, and the value must elide.
        QTest::addColumn<bool>("narrow");
        QTest::newRow("wide") << false;
        QTest::newRow("narrow") << true;
    }

    void matchValueStaysInsideTheView()
    {
        QFETCH(bool, narrow);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kMatchScene, QUrl(QStringLiteral("file:///test_rule_row_width/MatchScene.qml")));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* const view = root->findChild<QQuickItem*>(QStringLiteral("view"));
        QVERIFY(view);
        const QString longValue = QStringLiteral("org.freedesktop.impl.portal.desktop.kde");
        QTRY_VERIFY(findText(view, longValue) != nullptr);
        QQuickItem* const value = findText(view, longValue);

        QQuickItem* const valuePill = value->parentItem();
        QVERIFY(valuePill);

        const qreal unitStep = root->property("unitStep").toReal();
        QVERIFY(unitStep > 0.0);
        int width = 940;
        window->setWidth(width);
        QTRY_COMPARE(view->width(), qreal(width));
        QVERIFY(waitForFrame(window));
        if (narrow) {
            // Measure the parts left of the pill in the wide view, so the
            // narrow width does not depend on the font. The narrow view
            // gives the pill about half of its text, which is more than its
            // minimum of 48 px (3 * unitStep).
            const qreal pillLeft = valuePill->mapToItem(view, QPointF()).x();
            width = qCeil(pillLeft + valuePill->implicitWidth() / 2 + unitStep);
            window->setWidth(width);
            QTRY_COMPARE(view->width(), qreal(width));
            QVERIFY(waitForFrame(window));
            // A pill at its minimum would show a test setup that is wrong,
            // not a layout bug.
            QVERIFY2(valuePill->width() > unitStep * 3, qPrintable(QString::number(valuePill->width())));
            QVERIFY2(value->property("truncated").toBool(), qPrintable(QString::number(value->width())));
        } else {
            QVERIFY(!value->property("truncated").toBool());
        }
        QStringList failures;
        checkOverflow(view, 0.0, width, failures);
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join(QLatin1Char('\n'))));
    }

private:
    /// The window polishes the layouts of the row before it draws a frame.
    static bool waitForFrame(QQuickWindow* window)
    {
        QSignalSpy frames(window, &QQuickWindow::frameSwapped);
        window->update();
        return frames.wait(5000) || !frames.isEmpty();
    }
};

QTEST_MAIN(TestRuleRowWidth)
#include "test_rule_row_width.moc"
