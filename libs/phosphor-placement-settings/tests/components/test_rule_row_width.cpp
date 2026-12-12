// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_rule_row_width.cpp
 * @brief A rule row keeps each text and each control inside its own width.
 *
 * The row has the most badges that a rule can show, as a composite rule with
 * a category does. When the row is narrower than its parts prefer, the action
 * summary must give up width, and no part may reach past the right edge of the
 * row. A summary of a fixed width pushed the buttons of the row past its right
 * edge in a window of 940 px.
 *
 * The match view of an open row keeps a long value inside its width too. The
 * value pill of a condition elides.
 */

#include "helpers/KirigamiGuard.h"

#include <QFileInfo>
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
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings

Window {
    readonly property real gridUnit: Kirigami.Units.gridUnit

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
        sectionLabel: "Application"
    }
}
)";

const QByteArray kMatchScene = R"(
import QtQuick
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings

Window {
    readonly property real gridUnit: Kirigami.Units.gridUnit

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
        // The desktop style when it is installed, as in the settings app.
        QQmlEngine probe;
        const QStringList paths = probe.importPathList();
        for (const QString& path : paths) {
            if (QFileInfo::exists(path + QStringLiteral("/org/kde/desktop/Label.qml"))) {
                QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
                return;
            }
        }
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+")));
    }

    void everyPartStaysInsideTheRow_data()
    {
        // The width of the row: wider than its parts prefer, as wide, or so
        // narrow that the name column alone cannot give up the width. The
        // widths come from the parts of the row, so the cases follow the
        // style and the fonts.
        QTest::addColumn<QString>("shape");
        QTest::newRow("wider than its parts") << QStringLiteral("wide");
        QTest::newRow("as wide as its parts") << QStringLiteral("exact");
        QTest::newRow("narrower than its parts") << QStringLiteral("narrow");
    }

    void everyPartStaysInsideTheRow()
    {
        QFETCH(QString, shape);
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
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

        const qreal gridUnit = root->property("gridUnit").toReal();
        QVERIFY(gridUnit > 0.0);
        QQuickItem* const summary = findText(row, QStringLiteral("Excluded from placement and decorations"));
        QVERIFY(summary);
        QQuickItem* const name = findText(row, QStringLiteral("Steam notifications and dialogs"));
        QVERIFY(name);
        QQuickItem* const nameColumn = name->parentItem();
        QVERIFY(nameColumn);

        // The summary is 18 grid units wide at most and 6 at least.
        const qreal summaryWidest = gridUnit * 18;
        const qreal summaryNarrowest = gridUnit * 6;
        int width = qRound(row->implicitWidth());
        if (shape == QLatin1String("wide")) {
            width += qRound(gridUnit * 20);
        } else if (shape == QLatin1String("narrow")) {
            // All of the name column and half of what the summary can give.
            width -= qRound(nameColumn->implicitWidth() + (summaryWidest - summaryNarrowest) / 2);
        }
        QVERIFY(width > 0);
        window->setWidth(width);
        QTRY_COMPARE(row->width(), qreal(width));
        QVERIFY(waitForFrame(window));

        if (shape == QLatin1String("narrow")) {
            QVERIFY2(summary->width() < summaryWidest - 0.5, qPrintable(QString::number(summary->width())));
            QVERIFY2(summary->width() > summaryNarrowest - 0.5, qPrintable(QString::number(summary->width())));
        } else {
            QCOMPARE(qRound(summary->width()), qRound(summaryWidest));
        }

        const qreal left = row->property("leftPadding").toReal();
        const qreal right = width - row->property("rightPadding").toReal();
        // The parts of the row, inside its padding. The row itself is a
        // control that fills the window.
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
        REQUIRE_KIRIGAMI(engine);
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

        const qreal gridUnit = root->property("gridUnit").toReal();
        QVERIFY(gridUnit > 0.0);
        int width = 940;
        window->setWidth(width);
        QTRY_COMPARE(view->width(), qreal(width));
        QVERIFY(waitForFrame(window));
        if (narrow) {
            // Measure the parts left of the pill in the wide view, so the
            // narrow width does not depend on the font. The narrow view
            // gives the pill about half of its text, which is more than its
            // minimum of 3 grid units. One grid unit holds the margin and
            // the spacing right of the pill.
            const qreal pillLeft = valuePill->mapToItem(view, QPointF()).x();
            width = qCeil(pillLeft + valuePill->implicitWidth() / 2 + gridUnit);
            window->setWidth(width);
            QTRY_COMPARE(view->width(), qreal(width));
            QVERIFY(waitForFrame(window));
            // A pill at its minimum would show a test setup that is wrong,
            // not a layout bug.
            QVERIFY2(valuePill->width() > gridUnit * 3, qPrintable(QString::number(valuePill->width())));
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
