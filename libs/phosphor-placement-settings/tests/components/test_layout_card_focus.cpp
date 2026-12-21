// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_layout_card_focus.cpp
 * @brief A layout card keeps the keyboard focus on itself. Its corner buttons
 *        never take it.
 *
 * The card is a focus scope. A corner button that once had the focus would
 * keep the focus of the scope, also while hover-only display hides it. Tab
 * into the card or a click on the card would then give the focus to the
 * button, and Space would toggle a flag of the layout instead of selecting
 * the card.
 */

#include <QFileInfo>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>

#include <algorithm>
#include <memory>

namespace {

const QByteArray kScene = R"(
import QtQuick
import org.phosphor.placementsettings

Window {
    id: win

    property int hiddenCalls: 0
    property int autoAssignCalls: 0
    property int selections: 0

    // The descendant of @p item whose icon is @p iconName, or null.
    function buttonWithIcon(item: Item, iconName: string): Item {
        for (let i = 0; i < item.children.length; ++i) {
            const child = item.children[i];
            if (child.icon !== undefined && child.icon !== null && child.icon.name === iconName)
                return child;
            const found = buttonWithIcon(child, iconName);
            if (found)
                return found;
        }
        return null;
    }

    width: 400
    height: 400
    visible: true

    // A tab stop before the card.
    Item {
        objectName: "before"
        width: 10
        height: 10
        activeFocusOnTab: true
    }

    LayoutGridDelegate {
        objectName: "card"
        x: 20
        y: 20
        modelData: ({
                "id": "{aaaaaaaa-0000-4000-8000-000000000001}",
                "displayName": "Card",
                "zoneCount": 2,
                "zones": [],
                "autoAssign": false,
                "hiddenFromSelector": false
            })
        index: 0
        appSettings: QtObject {
            property bool autoAssignAllLayouts: false
            property string defaultLayoutId: ""
            property string defaultScrollingTemplate: ""
            property string defaultAutotileAlgorithm: ""
            property string labelFontFamily: ""
            property real labelFontSizeScale: 1
            property int labelFontWeight: Font.Bold
            property bool labelFontItalic: false
            property bool labelFontUnderline: false
            property bool labelFontStrikeout: false
        }
        library: QtObject {
            function setHidden(id: string, hidden: bool) {
                win.hiddenCalls += 1;
            }
            function setAutoAssign(id: string, on: bool) {
                win.autoAssignCalls += 1;
            }
        }
        cellWidth: 300
        cellHeight: 260
        // Hover shows the corner buttons.
        isHovered: true
        onSelected: win.selections += 1
    }
}
)";

bool hasModule(const QQmlEngine& engine, const QString& relativeDir)
{
    const QStringList paths = engine.importPathList();
    return std::any_of(paths.cbegin(), paths.cend(), [&](const QString& path) {
        return QFileInfo::exists(path + QLatin1Char('/') + relativeDir + QStringLiteral("/qmldir"));
    });
}

QQuickItem* buttonWithIcon(QObject* window, QQuickItem* card, const char* iconName)
{
    QQuickItem* found = nullptr;
    QMetaObject::invokeMethod(window, "buttonWithIcon", Q_RETURN_ARG(QQuickItem*, found), Q_ARG(QQuickItem*, card),
                              Q_ARG(QString, QString::fromLatin1(iconName)));
    return found;
}

} // namespace

class TestLayoutCardFocus : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // The desktop style when it is installed, as in the settings app. The
        // focus rule does not depend on the style.
        QQmlEngine probe;
        const QStringList paths = probe.importPathList();
        for (const QString& path : paths) {
            if (QFileInfo::exists(path + QStringLiteral("/org/kde/desktop/ToolButton.qml"))) {
                QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
                return;
            }
        }
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void init()
    {
        // The card must load with no QML warning. Set for each test, because
        // QTest clears the patterns after each test function.
        QTest::failOnWarning(QRegularExpression(QStringLiteral("\\.qml:\\d+|<Unknown File>|No such method")));
    }

    /// The corner buttons are no tab stops, and a click on one runs its
    /// toggle but takes no focus. Tab and a click on the card focus the card,
    /// and Space selects it. Space runs no toggle.
    void cornerButtonsNeverHoldTheFocus_data()
    {
        QTest::addColumn<QByteArray>("icon");
        QTest::addColumn<QByteArray>("calls");
        QTest::newRow("visibility") << QByteArray("view-visible") << QByteArray("hiddenCalls");
        QTest::newRow("auto-assign") << QByteArray("window-new") << QByteArray("autoAssignCalls");
    }

    void cornerButtonsNeverHoldTheFocus()
    {
        QFETCH(QByteArray, icon);
        QFETCH(QByteArray, calls);
        QQmlEngine engine;
        if (!hasModule(engine, QStringLiteral("org/kde/kirigami"))) {
            if (qEnvironmentVariableIsSet("CI")) {
                QFAIL("Kirigami is not installed");
            }
            QSKIP("Kirigami is not installed");
        }
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("qrc:/test_layout_card_focus.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* const card = root->findChild<QQuickItem*>(QStringLiteral("card"));
        auto* const before = root->findChild<QQuickItem*>(QStringLiteral("before"));
        QVERIFY(card && before);
        QQuickItem* const button = buttonWithIcon(window, card, icon.constData());
        QVERIFY2(button, icon.constData());
        QTRY_VERIFY(button->isVisible() && button->width() > 0);

        // Tab into the card and Tab again. The second Tab leaves the card and
        // skips the button. Shift+Tab comes back to the card, and Space selects it.
        before->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(before->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(card->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Tab);
        QQuickItem* const next = window->activeFocusItem();
        QVERIFY(next);
        QVERIFY(next != card && !card->isAncestorOf(next));
        QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_VERIFY(card->hasActiveFocus());
        const int selections = root->property("selections").toInt();
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(root->property(calls.constData()).toInt(), 0);
        QCOMPARE(root->property("selections").toInt(), selections + 1);

        // A click on the button runs its toggle, and the focus stays on the card.
        const QPoint center = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center);
        QTRY_COMPARE(root->property(calls.constData()).toInt(), 1);
        QVERIFY(card->hasActiveFocus());
        QVERIFY(!button->hasActiveFocus());

        // A click on the card body, then Space.
        before->forceActiveFocus(Qt::TabFocusReason);
        const QPoint body = card->mapToScene(QPointF(card->width() / 2, card->height() - 8)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, body);
        QTRY_VERIFY(card->hasActiveFocus());
        QVERIFY(!button->hasActiveFocus());
        const int clickSelections = root->property("selections").toInt();
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(root->property(calls.constData()).toInt(), 1);
        QCOMPARE(root->property("selections").toInt(), clickSelections + 1);
    }

    /// The selection is not the mark of the card in use. A selected card that
    /// no screen runs gets no in-use look and no "In use" label. A card that
    /// a screen runs gets both. The focus frame shows after Tab and not after
    /// a click.
    void inUseSelectionAndFocusAreApart()
    {
        QQmlEngine engine;
        if (!hasModule(engine, QStringLiteral("org/kde/kirigami"))) {
            if (qEnvironmentVariableIsSet("CI")) {
                QFAIL("Kirigami is not installed");
            }
            QSKIP("Kirigami is not installed");
        }
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("qrc:/test_layout_card_focus.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* const card = root->findChild<QQuickItem*>(QStringLiteral("card"));
        auto* const before = root->findChild<QQuickItem*>(QStringLiteral("before"));
        auto* const thumbnail = root->findChild<QQuickItem*>(QStringLiteral("thumbnail"));
        auto* const label = root->findChild<QQuickItem*>(QStringLiteral("inUseLabel"));
        auto* const frame = root->findChild<QQuickItem*>(QStringLiteral("focusFrame"));
        QVERIFY(card && before && thumbnail && label && frame);

        card->setProperty("isSelected", true);
        QVERIFY(!card->property("isInUse").toBool());
        QVERIFY(!thumbnail->property("isActive").toBool());
        QVERIFY(!label->isVisible());

        card->setProperty("inUseScreens", QStringLiteral("DP-1"));
        QVERIFY(card->property("isInUse").toBool());
        QVERIFY(thumbnail->property("isActive").toBool());
        QVERIFY(label->isVisible());
        QVERIFY(card->property("inUseText").toString().contains(QStringLiteral("DP-1")));

        card->setProperty("isSelected", false);
        QVERIFY(thumbnail->property("isActive").toBool());

        before->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(card->hasActiveFocus());
        QVERIFY(frame->isVisible());

        before->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(!frame->isVisible());
        const QPoint body = card->mapToScene(QPointF(card->width() / 2, card->height() - 8)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, body);
        QTRY_VERIFY(card->hasActiveFocus());
        QVERIFY(!frame->isVisible());
    }
};

QTEST_MAIN(TestLayoutCardFocus)
#include "test_layout_card_focus.moc"
