// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_font_picker_dialog.cpp
 * @brief The font dialog keeps the default font apart from a font that the
 *        user selects by name, also when both are the same font.
 */

#include "helpers/KirigamiGuard.h"
#include "pages/fontstyles.h"

#include <QFontDatabase>
#include <QGuiApplication>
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
import org.phosphor.placementsettings

ApplicationWindow {
    id: win

    required property QtObject fonts
    property alias dialog: picker

    width: 900
    height: 700
    visible: true

    FontPickerDialog {
        id: picker

        defaultLabel: "No family"
        parent: win.contentItem
        fonts: win.fonts
    }
}
)";

} // namespace

class TestFontPickerDialog : public QObject
{
    Q_OBJECT

private:
    QQmlEngine m_engine;
    PhosphorPlacementSettings::FontStyles m_fonts;
    std::unique_ptr<QObject> m_window;
    QObject* m_dialog = nullptr;
    QString m_appFamily;

    /// Opens the dialog with the saved family @p saved.
    void open(const QString& saved)
    {
        m_dialog->setProperty("selectedFamily", saved);
        QVERIFY(QMetaObject::invokeMethod(m_dialog, "open"));
    }
    void select(const QString& family)
    {
        QVERIFY(QMetaObject::invokeMethod(m_dialog, "selectFamily", Q_ARG(QVariant, family)));
    }
    /// The family that the dialog gives back.
    QString accept()
    {
        QMetaObject::invokeMethod(m_dialog, "accept");
        return m_dialog->property("selectedFamily").toString();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        REQUIRE_KIRIGAMI(m_engine);
        const QStringList families = QFontDatabase::families();
        if (families.isEmpty())
            QSKIP("no font is installed");
        // The font of the application is one of the list, as when a host
        // sets its own font.
        m_appFamily = families.constFirst();
        QGuiApplication::setFont(QFont(m_appFamily));
        QQmlComponent component(&m_engine);
        component.setData(kScene, QUrl(QStringLiteral("qrc:/test_font_picker_dialog.qml")));
        m_window.reset(component.createWithInitialProperties(
            {{QStringLiteral("fonts"), QVariant::fromValue<QObject*>(&m_fonts)}}));
        QVERIFY2(m_window, qPrintable(component.errorString()));
        m_dialog = m_window->property("dialog").value<QObject*>();
        QVERIFY(m_dialog);
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("\\.(qml|js):\\d+")));
    }

    void cleanupTestCase()
    {
        m_window.reset();
    }

    void aSavedFontStaysWhenItIsTheFontOfTheApplication()
    {
        open(m_appFamily);
        QCOMPARE(accept(), m_appFamily);
        // Also when the user selects it again.
        open(m_appFamily);
        select(m_appFamily);
        QCOMPARE(accept(), m_appFamily);
    }

    void theFontOfTheApplicationCanBeSelectedByName()
    {
        open(QString());
        select(m_appFamily);
        QCOMPARE(accept(), m_appFamily);
    }

    void theDefaultIsTheFirstRowAndGivesNoFamily()
    {
        open(m_appFamily);
        const QStringList rows = m_dialog->property("visibleFamilies").toStringList();
        QVERIFY(!rows.isEmpty());
        QCOMPARE(rows.constFirst(), QString());
        select(QString());
        // The styles and the preview are those of the font that shows.
        QCOMPARE(m_dialog->property("workingFamily").toString(), m_appFamily);
        QCOMPARE(accept(), QString());
        open(QString());
        QCOMPARE(accept(), QString());
    }

    /// The list shows one chosen row, and the keys reach the default row.
    void theListShowsAndSelectsTheDefaultRow()
    {
        auto* const window = qobject_cast<QQuickWindow*>(m_window.get());
        QVERIFY(window);
        open(m_appFamily);
        auto* const list = m_dialog->findChild<QQuickItem*>(QStringLiteral("font-family-list"));
        QVERIFY(list);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
        const auto row = [list](int index) {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, index));
            return item;
        };
        QTRY_VERIFY(row(0) && row(1));
        QCOMPARE(row(0)->property("text").toString(), QStringLiteral("No family"));
        QVERIFY(!row(0)->property("highlighted").toBool());
        QVERIFY(row(1)->property("highlighted").toBool());

        // The dialog moves the focus to the search field after it opens.
        QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->inherits("QQuickTextField"));
        list->forceActiveFocus();
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(row(0)->property("highlighted").toBool());
        QVERIFY(!row(1)->property("highlighted").toBool());
        QCOMPARE(accept(), QString());

        open(QString());
        QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
        accept();
    }

    /// The row, the styles and the preview have the font that the page names.
    void thePageGivesTheDefaultFamily()
    {
        const QString other = QFontDatabase::families().constLast();
        const QVariant before = m_dialog->property("defaultFamily");
        m_dialog->setProperty("defaultFamily", other);
        open(QString());
        QCOMPARE(m_dialog->property("workingFamily").toString(), other);
        QCOMPARE(accept(), QString());
        m_dialog->setProperty("defaultFamily", before);
    }

    void aSearchFindsTheDefault()
    {
        open(QString());
        m_dialog->setProperty("searchText", QStringLiteral("no fam"));
        QVERIFY(m_dialog->property("visibleFamilies").toStringList().contains(QString()));
        m_dialog->setProperty("searchText", QStringLiteral("no font has this name"));
        QVERIFY(m_dialog->property("visibleFamilies").toStringList().isEmpty());
        accept();
    }

    void aSavedFontThatIsNotInstalledStays()
    {
        open(QStringLiteral("Not An Installed Font"));
        QCOMPARE(accept(), QStringLiteral("Not An Installed Font"));
    }
};

QTEST_MAIN(TestFontPickerDialog)
#include "test_font_picker_dialog.moc"
