// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The combo boxes that replace the popup of the desktop style (WideComboBox,
// ProfileComboBox), under that style, as a settings window runs them. The
// style builds its own popup, a Menu whose Repeater uses the delegateModel of
// the combo box, before the replacement exists, and that Menu stays alive. A
// combo box with two or more entries must not log a QML or item-stacking
// warning while it is built, opened and closed, and the open list must hold
// every row.

#include <QFileInfo>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>

#include <memory>

class TestComboPopupDelegates : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // A settings host picks org.kde.desktop when it is installed. The
        // Basic and Fusion styles skip their own popup when a derived type
        // replaces it, so the warning cannot show under them.
        QQmlEngine probe;
        bool found = false;
        const QStringList paths = probe.importPathList();
        for (const QString& path : paths) {
            if (QFileInfo::exists(path + QStringLiteral("/org/kde/desktop/ComboBox.qml"))) {
                found = true;
                break;
            }
        }
        if (!found) {
            // CI installs the style (.github/ci/*-packages.txt), so a CI run
            // without it is an error, not a skip.
            if (qEnvironmentVariableIsSet("CI")) {
                QFAIL("The org.kde.desktop Qt Quick Controls style (qqc2-desktop-style) is not installed");
            }
            QSKIP("The org.kde.desktop Qt Quick Controls style (qqc2-desktop-style) is not installed");
        }
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("Cannot stack|(\\.(qml|js)|<Unknown File>):\\d+")));
    }

    void theOpenListHoldsEveryRowWithNoWarning_data()
    {
        QTest::addColumn<QString>("module");
        QTest::addColumn<QString>("comboBox");

        QTest::newRow("WideComboBox") << QStringLiteral("org.phosphor.control")
                                      << QStringLiteral(
                                             "WideComboBox { id: combo; model: [\"None\", \"Work\", \"Home\"] }");
        QTest::newRow("ProfileComboBox")
            << QStringLiteral("org.phosphor.placementsettings")
            << QStringLiteral(
                   "ProfileComboBox { id: combo; model: [{ id: \"\", name: \"None\", signature: \"\" },"
                   " { id: \"a\", name: \"Work\", signature: \"\" }, { id: \"b\", name: \"Home\", signature: \"\" }] "
                   "}");
    }

    void theOpenListHoldsEveryRowWithNoWarning()
    {
        QFETCH(QString, module);
        QFETCH(QString, comboBox);

        QQmlEngine engine;
        QQmlComponent component(&engine);
        const QByteArray qml = QStringLiteral(
                                   "import QtQuick\n"
                                   "import %1\n"
                                   "Window {\n"
                                   "    width: 400\n"
                                   "    height: 400\n"
                                   "    visible: true\n"
                                   "    property alias combo: combo\n"
                                   "    %2\n"
                                   "}\n")
                                   .arg(module, comboBox)
                                   .toUtf8();
        component.setData(qml, QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* const combo = root->property("combo").value<QQuickItem*>();
        QVERIFY(combo);
        QCOMPARE(combo->property("count").toInt(), 3);
        auto* const popup = combo->property("popup").value<QObject*>();
        QVERIFY(popup);

        // Twice: the second opening reuses the rows of the first.
        for (int round = 0; round < 2; ++round) {
            QMetaObject::invokeMethod(popup, "open");
            QTRY_VERIFY(popup->property("opened").toBool());
            auto* const list = popup->property("contentItem").value<QQuickItem*>();
            QVERIFY(list);
            auto* const content = list->property("contentItem").value<QQuickItem*>();
            QVERIFY(content);
            // The list builds its rows when it polishes, after it takes the
            // model on opening.
            const auto rowAt = [list](int row) {
                QQuickItem* item = nullptr;
                QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, row));
                return item;
            };
            for (int row = 0; row < 3; ++row) {
                QTRY_VERIFY2(rowAt(row), qPrintable(QStringLiteral("row %1 in round %2").arg(row).arg(round)));
                QCOMPARE(rowAt(row)->parentItem(), content);
            }
            // The popup grew to show every row.
            QTRY_VERIFY(list->height() >= rowAt(2)->y() + rowAt(2)->height());
            QMetaObject::invokeMethod(popup, "close");
            QTRY_VERIFY(!popup->property("visible").toBool());
        }
    }
};

QTEST_MAIN(TestComboPopupDelegates)
#include "test_combo_popup_delegates.moc"
