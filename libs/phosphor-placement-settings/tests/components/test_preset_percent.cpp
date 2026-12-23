// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_preset_percent.cpp
 * @brief The field for a new preset shows "55%", with the sign in the text of
 *        the number, and no label with a sign of its own.
 */

#include "helpers/KirigamiGuard.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QRegularExpression>
#include <QTest>

#include <memory>

namespace {

const QByteArray kEditor = R"(
PresetListEditor {
    width: 600
    presets: "0.5"
    commit: list => {}
    cardName: "%1% preset"
    removeName: "Remove the %1% preset"
    addValueName: "New preset"
    addName: "Add the preset"
    maxEntries: 16
}
)";

QList<QQuickItem*> descendants(QQuickItem* item)
{
    QList<QQuickItem*> out;
    const auto children = item->childItems();
    for (QQuickItem* child : children) {
        out << child << descendants(child);
    }
    return out;
}

} // namespace

class TestPresetPercent : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void theSignIsInTheNumber()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("\\.qml:\\d+|<Unknown File>")));
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);

        const QByteArray import =
            "import \"" + QUrl::fromLocalFile(QStringLiteral(P_MODULE_QML_DIR "/pages/scrolling")).toEncoded() + "\"";
        QQmlComponent component(&engine);
        component.setData(import + kEditor, QUrl(QStringLiteral("qrc:/test_preset_percent.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const editor = qobject_cast<QQuickItem*>(root.get());
        QVERIFY(editor);

        QQuickItem* spinBox = nullptr;
        const auto items = descendants(editor);
        for (QQuickItem* item : items) {
            if (item->inherits("QQuickSpinBox")) {
                spinBox = item;
            }
            QVERIFY(item->property("text").toString() != QLatin1String("%"));
        }
        QVERIFY(spinBox);
        QCOMPARE(spinBox->property("displayText").toString(),
                 QString::number(spinBox->property("value").toInt()) + QLatin1Char('%'));
    }
};

QTEST_MAIN(TestPresetPercent)
#include "test_preset_percent.moc"
