// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ShortcutCaptureField records Shift with a letter, drops the Shift that only
// typed a symbol, and takes a chord that is also a shortcut of the window.

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTest>

#include <memory>

#include "helpers/KirigamiGuard.h"

namespace {

const QByteArray kPage = R"(
import QtQuick
import org.phosphor.placementsettings

Window {
    id: page

    property string stored: "Meta+Return"
    property alias field: field

    width: 300
    height: 200
    visible: true

    Shortcut {
        sequence: "Ctrl+PgDown"
        onActivated: page.stored = "the window took the chord"
    }

    ShortcutCaptureField {
        id: field

        width: 250
        requireModifier: true
        keySequence: page.stored
        shortcuts: QtObject {
            function canonical(chord) { return chord; }
            function conflict(chord, selfKey) { return { conflict: false }; }
            function canBlock() { return true; }
            function setBlocked(blocked) { return true; }
        }
        onKeySequenceModified: sequence => page.stored = sequence
    }
}
)";

} // namespace

class TestShortcutCaptureField : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void aChordIsRecorded_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("modifiers");
        QTest::addColumn<QString>("chord");
        QTest::newRow("Shift with a letter")
            << int(Qt::Key_T) << int(Qt::ShiftModifier | Qt::MetaModifier) << QStringLiteral("Meta+Shift+T");
        QTest::newRow("Shift of a symbol")
            << int(Qt::Key_Exclam) << int(Qt::ShiftModifier | Qt::ControlModifier) << QStringLiteral("Ctrl+!");
        QTest::newRow("a shortcut of the window")
            << int(Qt::Key_PageDown) << int(Qt::ControlModifier) << QStringLiteral("Ctrl+PgDown");
    }

    void aChordIsRecorded()
    {
        QFETCH(int, key);
        QFETCH(int, modifiers);
        QFETCH(QString, chord);
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        QQmlComponent component(&engine);
        component.setData(kPage, QUrl(QStringLiteral("qrc:/test/Shortcut.qml")));
        const std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        auto* const field = window->property("field").value<QQuickItem*>();
        QVERIFY(field);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        field->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(field->property("capturing").toBool());
        const QString prompt = field->property("text").toString();
        QTest::keyPress(window, Qt::Key_Shift, Qt::ShiftModifier);
        // Shift with a letter types a capital letter, so it is no global shortcut.
        QTest::keyClick(window, Qt::Key_Y, Qt::ShiftModifier);
        QCOMPARE(window->property("stored").toString(), QStringLiteral("Meta+Return"));
        QVERIFY(field->property("capturing").toBool());
        // No typed text goes into the field while it records.
        QCOMPARE(field->property("text").toString(), prompt);
        QTest::keyClick(window, Qt::Key(key), Qt::KeyboardModifiers(modifiers));
        QCOMPARE(window->property("stored").toString(), chord);
        QVERIFY(!field->property("capturing").toBool());
        QVERIFY(field->property("readOnly").toBool());
        QCOMPARE(field->property("text").toString(), chord);
    }
};

QTEST_MAIN(TestShortcutCaptureField)
#include "test_shortcut_capture_field.moc"
