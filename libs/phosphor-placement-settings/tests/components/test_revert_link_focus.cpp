// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_revert_link_focus.cpp
 * @brief Each link that reverts an animation override shows the keyboard focus.
 *
 * A link without a sign of focus lets a user revert an override with Return
 * and not see where the focus is. The sign must not change the width of the
 * link, because the row would move.
 */

#include <QFont>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTest>

#include <memory>

namespace {

const QByteArray kScene = R"(
import QtQuick
import Phosphor.Style as Style
import org.phosphor.placementsettings

Style.ApplicationWindow {
    property alias editor: editor
    property alias elsewhere: elsewhere

    width: 900
    height: 900
    visible: true

    Item {
        id: elsewhere
        focus: true
    }

    AnimationProfileEditor {
        id: editor

        width: parent.width
        animations: QtObject {
            property int durationMin: 0
            property int durationMax: 1000
            property real springOmegaMin: 1
            property real springOmegaMax: 50
            property real springZetaMin: 0.1
            property real springZetaMax: 2

            signal userPresetsChanged

            function userPresets() {
                return [];
            }
        }
        shaderPresetBridge: null
        shaderSupportsPresets: false
        shaderOwnParams: ({})
        showOverrideStatus: true
        curveOverridden: true
        durationOverridden: true
        shaderOverrideStored: true
        shaderPackRemovable: false
    }
}
)";

/// The first visible item below @p item whose text is @p text.
QQuickItem* findText(QQuickItem* item, const QString& text)
{
    if (item->isVisible() && item->property("text").toString() == text) {
        return item;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* const child : children) {
        if (QQuickItem* const found = findText(child, text)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

class TestRevertLinkFocus : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void theLinkShowsTheFocus_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("effect");

        QTest::newRow("curve") << QStringLiteral("Revert curve to inherited") << QString();
        QTest::newRow("duration") << QStringLiteral("Revert duration to inherited") << QString();
        // The shader link is in another row when the event has a pack.
        QTest::newRow("no shader") << QStringLiteral("Revert shader to inherited") << QString();
        QTest::newRow("shader") << QStringLiteral("Revert shader to inherited") << QStringLiteral("pack");
    }

    void theLinkShowsTheFocus()
    {
        QFETCH(QString, text);
        QFETCH(QString, effect);

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("qrc:/test_revert_link_focus.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* const editor = window->property("editor").value<QQuickItem*>();
        auto* const elsewhere = window->property("elsewhere").value<QQuickItem*>();
        QVERIFY(editor && elsewhere);
        editor->setProperty("shaderEffectId", effect);

        QQuickItem* const link = findText(editor, text);
        QVERIFY(link);
        elsewhere->forceActiveFocus();
        QVERIFY(!link->hasActiveFocus());
        const QFont idle = link->property("font").value<QFont>();
        const qreal width = link->implicitWidth();

        link->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(link->hasActiveFocus());
        const QFont focused = link->property("font").value<QFont>();
        QVERIFY(!idle.underline());
        QVERIFY(focused.underline());
        QCOMPARE(focused.bold(), idle.bold());
        QCOMPARE(link->implicitWidth(), width);
    }
};

QTEST_MAIN(TestRevertLinkFocus)
#include "test_revert_link_focus.moc"
