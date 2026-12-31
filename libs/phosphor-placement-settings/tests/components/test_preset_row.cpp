// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_preset_row.cpp
 * @brief "Update preset" keeps the values of the preset that the user did not change.
 *
 * The bridge replaces the whole map of the preset. A row that did not load the
 * values of the preset when the user selected it removes them at the update.
 */

#include "helpers/KirigamiGuard.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTest>
#include <QVariantMap>

#include <memory>

namespace {

const QByteArray kScene = R"(
import QtQuick
import QtQuick.Controls
import org.phosphor.placementsettings

ApplicationWindow {
    id: host

    property string presetId: ""
    property var deltas: ({})
    property var saved: ({
        "first": { "size": 80, "glitch": 1 },
        "second": { "size": 10, "glitch": 0.5 }
    })
    property alias row: row

    width: 900
    height: 300
    visible: true

    QtObject {
        id: bridge

        signal presetsChanged(string packId)
        signal presetWriteFailed(string reason)

        function presetsFor(packId) {
            return Object.keys(host.saved).map(id => ({ "id": id, "name": id, "readOnly": false }));
        }
        function presetParams(packId, presetId) {
            return host.saved[presetId] || ({});
        }
        function canUsePresetName(name) {
            return true;
        }
        function updatePreset(presetId, params) {
            const next = Object.assign({}, host.saved);
            next[presetId] = params;
            host.saved = next;
            bridge.presetsChanged("pack");
            return true;
        }
    }

    PresetRow {
        id: row

        packId: "pack"
        presetBridge: bridge
        presetId: host.presetId
        deltas: host.deltas
        onPresetSelected: id => {
            host.deltas = {};
            host.presetId = id;
        }
        onRevertRequested: host.deltas = {}
    }
}
)";

/// The visual descendant of @p item with the object name @p name.
QQuickItem* findNamed(QQuickItem* item, const QString& name)
{
    if (item->objectName() == name) {
        return item;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* const child : children) {
        if (QQuickItem* const found = findNamed(child, name)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

class TestPresetRow : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void updateKeepsTheOtherValues_data()
    {
        QTest::addColumn<QString>("before");

        QTest::newRow("from None") << QString();
        QTest::newRow("from another preset") << QStringLiteral("second");
    }

    void updateKeepsTheOtherValues()
    {
        QFETCH(QString, before);

        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("qrc:/test_preset_row.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const row = root->property("row").value<QQuickItem*>();
        QVERIFY(row);
        root->setProperty("presetId", before);

        QVERIFY(QMetaObject::invokeMethod(row, "presetSelected", Q_ARG(QString, QStringLiteral("first"))));
        QCOMPARE(root->property("presetId").toString(), QStringLiteral("first"));
        root->setProperty("deltas", QVariantMap{{QStringLiteral("glitch"), 0.25}});

        QQuickItem* const update = findNamed(row, QStringLiteral("updatePresetButton"));
        QVERIFY(update);
        QTRY_VERIFY(update->isVisible());
        QVERIFY(QMetaObject::invokeMethod(update, "clicked"));

        const QVariantMap first = root->property("saved").toMap().value(QStringLiteral("first")).toMap();
        QCOMPARE(first.value(QStringLiteral("glitch")).toDouble(), 0.25);
        QCOMPARE(first.value(QStringLiteral("size")).toInt(), 80);
    }
};

QTEST_MAIN(TestPresetRow)
#include "test_preset_row.moc"
