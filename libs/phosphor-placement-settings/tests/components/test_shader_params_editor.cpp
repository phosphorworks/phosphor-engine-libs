// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_shader_params_editor.cpp
 * @brief The editor of the shader parameters: the text of the pack for each
 *        parameter, the image field, the locks and the number fields. Also the
 *        tooltips of the preset buttons and of the curve preview.
 */

#include <QGuiApplication>
#include <QHash>
#include <QStyleHints>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>

#include <memory>

namespace {

const QByteArray kWindow = R"(
import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings
Window {
    id: window
    width: 720
    height: 900
    visible: true
    property int returns: 0
    Item {
        id: host
        anchors.fill: parent
        Keys.onReturnPressed: window.returns += 1
        %1
    }
}
)";

const QByteArray kEditor = R"(
PlacementShaderParamsEditor {
    objectName: "editor"
    property var randomized: null
    property var defaults: null
    property string changedId: ""
    property var changedValue: null
    enableImage: true
    effectId: "pack"
    parameters: [
        { "id": "speed", "name": "Speed", "type": "float", "min": 0, "max": 2, "step": 0.25, "default": 1, "description": "How fast the wave moves" },
        { "id": "count", "name": "Count", "type": "int", "min": 0, "max": 9, "default": 3 },
        { "id": "mode", "name": "Mode", "type": "enum", "enumOptions": ["soft", "hard"], "default": "soft" },
        { "id": "mask", "name": "Mask", "type": "image", "default": "" }
    ]
    currentValues: ({ "speed": 0.75, "count": 7, "mode": "gone", "mask": "/packs/shapes/star.svg", "mask_svgSize": 512 })
    onRandomizeRequested: rolled => randomized = rolled
    onResetRequested: values => defaults = values
    onValueChanged: (effect, id, value) => { changedId = id; changedValue = value; }
}
)";

QQuickItem* findItem(QQuickItem* node, const QString& objectName)
{
    if (node->objectName() == objectName) {
        return node;
    }
    const auto children = node->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

struct Scene
{
    QQmlEngine engine;
    std::unique_ptr<QObject> root;
    QQuickWindow* window = nullptr;

    explicit Scene(const QByteArray& body)
    {
        QQmlComponent component(&engine);
        QByteArray source = kWindow;
        source.replace("%1", body);
        component.setData(source, QUrl(QStringLiteral("qrc:/test_shader_params_editor.qml")));
        root.reset(component.create());
        window = qobject_cast<QQuickWindow*>(root.get());
        if (window == nullptr) {
            qWarning().noquote() << component.errorString();
        }
    }

    bool ready() const
    {
        return window != nullptr && QTest::qWaitForWindowExposed(window);
    }

    QQuickItem* item(const char* objectName) const
    {
        return findItem(window->contentItem(), QLatin1String(objectName));
    }

    /// The tooltip @p tipName of the row @p rowName.
    QObject* tip(const char* rowName, const char* tipName) const
    {
        QQuickItem* row = item(rowName);
        const auto items = row != nullptr ? row->childItems() : QList<QQuickItem*>();
        for (QQuickItem* child : items) {
            if (QObject* found = child->findChild<QObject*>(QLatin1String(tipName))) {
                return found;
            }
        }
        return nullptr;
    }

    /// Put the pointer above @p target, first from outside.
    void hover(QQuickItem* target, QPointF at = {}) const
    {
        QTest::mouseMove(window, QPoint(1, window->height() - 1));
        // The layout of the scene is complete after a frame.
        QTest::qWait(50);
        const QPointF local = at.isNull() ? QPointF(target->width() / 2, target->height() / 2) : at;
        QTest::mouseMove(window, target->mapToScene(local).toPoint());
    }
};

} // namespace

class TestShaderParamsEditor : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
        // The offscreen platform has no hover, and a real desktop has it.
        QGuiApplication::styleHints()->setUseHoverEffects(true);
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("\\.qml:\\d+|<Unknown File>|Binding loop")));
    }

    void theDescriptionOfTheParameterIsInATooltip()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* row = scene.item("paramRow_speed");
        QVERIFY(row);
        QObject* tip = scene.tip("paramRow_speed", "paramTip_speed");
        QVERIFY(tip);
        QCOMPARE(tip->property("text").toString(), QStringLiteral("How fast the wave moves"));
        QVERIFY(!tip->property("visible").toBool());
        scene.hover(row, QPointF(20, row->height() / 2));
        QTRY_VERIFY(tip->property("visible").toBool());

        // A parameter with no description has no tooltip.
        QObject* emptyTip = scene.tip("paramRow_count", "paramTip_count");
        QVERIFY(emptyTip);
        QQuickItem* countRow = scene.item("paramRow_count");
        scene.hover(countRow, QPointF(20, countRow->height() / 2));
        QTRY_VERIFY(!tip->property("visible").toBool());
        QTest::qWait(700);
        QVERIFY(!emptyTip->property("visible").toBool());
    }

    void aCutNameIsInTheTooltip()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QObject* const tip = scene.tip("paramRow_speed", "paramTip_speed");
        QVERIFY(tip);
        QCOMPARE(tip->property("text").toString(), QStringLiteral("How fast the wave moves"));
        QQuickItem* const editor = scene.item("editor");
        const qreal width = editor->width();
        // The slider leaves less than the name needs.
        editor->setWidth(scene.item("paramRow_speed")->implicitWidth() - 10);
        QTRY_COMPARE(tip->property("text").toString(), QStringLiteral("Speed\nHow fast the wave moves"));
        editor->setWidth(width);
        QTRY_COMPARE(tip->property("text").toString(), QStringLiteral("How fast the wave moves"));
    }

    void aChangeOnTopOfAPresetIsInTheTooltip()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* editor = scene.item("editor");
        editor->setProperty("overriddenParams", QVariantMap{{QStringLiteral("count"), true}});
        QObject* tip = scene.tip("paramRow_count", "paramTip_count");
        QVERIFY(tip);
        QCOMPARE(tip->property("text").toString(), QString());
        editor->setProperty("hasPreset", true);
        QCOMPARE(tip->property("text").toString(), QStringLiteral("Changed here, on top of the selected preset."));
        // The row then has a reset button, which already shows the change.
        editor->setProperty("supportsSingleParamClear", true);
        QCOMPARE(tip->property("text").toString(), QString());
    }

    void aValueThatThePackLostStaysVisible()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* combo = scene.item("paramCombo_mode");
        QVERIFY(combo);
        QCOMPARE(combo->property("displayText").toString(), QStringLiteral("gone"));
    }

    void theImageHasItsNameAClearButtonAndASize()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* editor = scene.item("editor");
        QQuickItem* button = scene.item("paramImage_mask");
        QQuickItem* clear = scene.item("paramImageClear_mask");
        QQuickItem* size = scene.item("paramImageSize_mask");
        QVERIFY(button);
        QVERIFY(clear);
        QVERIFY(size);
        QCOMPARE(button->property("text").toString(), QStringLiteral("star.svg"));
        QVERIFY(clear->isVisible());
        QVERIFY(size->isVisible());
        QCOMPARE(size->property("value").toInt(), 512);

        size->setProperty("value", 640);
        QVERIFY(QMetaObject::invokeMethod(size, "valueModified"));
        QCOMPARE(editor->property("changedId").toString(), QStringLiteral("mask_svgSize"));
        QCOMPARE(editor->property("changedValue").toInt(), 640);

        QTest::mouseClick(scene.window, Qt::LeftButton, {},
                          clear->mapToScene(QPointF(clear->width() / 2, clear->height() / 2)).toPoint());
        QCOMPARE(editor->property("changedId").toString(), QStringLiteral("mask"));
        QCOMPARE(editor->property("changedValue").toString(), QString());

        editor->setProperty("currentValues", QVariantMap{{QStringLiteral("mask"), QStringLiteral("/a/photo.png")}});
        QCOMPARE(button->property("text").toString(), QStringLiteral("photo.png"));
        QVERIFY(!size->isVisible());
        editor->setProperty("currentValues", QVariantMap{});
        QCOMPARE(button->property("text").toString(), QStringLiteral("Choose image…"));
        QVERIFY(!clear->isVisible());
    }

    void theNamesHaveRoomInTheDialog_data()
    {
        QTest::addColumn<bool>("isDialog");
        QTest::addColumn<bool>("isGrouped");
        QTest::newRow("other editors") << false << false;
        QTest::newRow("other editors, in a group") << false << true;
        QTest::newRow("dialog") << true << false;
        QTest::newRow("dialog, in a group") << true << true;
    }

    // The dialog keeps the place of the reset button free and has shorter tracks. The other editors keep their look.
    void theNamesHaveRoomInTheDialog()
    {
        QFETCH(bool, isDialog);
        QFETCH(bool, isGrouped);
        // The rows of a group of parameters are 24 narrower.
        QByteArray body = R"(
SettingGroup { width: 500
PlacementShaderParamsEditor {
    objectName: "editor"
    width: %3
    %2
    enableImage: true
    effectId: "pack"
    parameters: [
        { %4"id": "audio", "name": "Audio Reactivity", "type": "float", "min": 0, "max": 2, "default": 1 },
        { %4"id": "scale", "name": "Terrain Scale", "type": "float", "min": 0, "max": 2, "step": 0.05, "default": 1 },
        { %4"id": "top", "name": "Max Height", "type": "float", "min": 0, "max": 2, "default": 1 },
        { %4"id": "camera", "name": "Camera Height", "type": "float", "min": 0, "max": 2, "default": 1 },
        { %4"id": "count", "name": "Count", "type": "int", "min": 0, "max": 9, "default": 3 },
        { %4"id": "mode", "name": "Mode", "type": "enum", "enumOptions": ["soft", "hard"], "default": "soft" },
        { %4"id": "glow", "name": "Glow", "type": "bool", "default": false },
        { %4"id": "tint", "name": "Tint", "type": "color", "default": "#FF102030" },
        { %4"id": "mask", "name": "Mask", "type": "image", "default": "" }
    ]
    currentValues: ({})
}
}
)";
        body.replace("%2", isDialog ? "reservesReset: true; trackWidth: 130" : "");
        body.replace("%3", isGrouped ? "400" : "376");
        body.replace("%4", isGrouped ? "\"group\": \"Look\", " : "");
        Scene s(body);
        QVERIFY(s.ready());
        QQuickItem* const editor = s.item("editor");
        const auto* const track = s.item("paramSlider_audio")->property("background").value<QQuickItem*>();
        QVERIFY(track != nullptr);
        QCOMPARE(track->width(), isDialog ? 130.0 : 190.0);
        const auto label = [](QQuickItem* row) -> QQuickItem* {
            const auto items = row->childItems();
            for (QQuickItem* child : items) {
                if (child->property("elide").isValid() && child->property("text") == row->property("text")) {
                    return child;
                }
            }
            return nullptr;
        };
        const QStringList ids = {QStringLiteral("audio"),  QStringLiteral("scale"), QStringLiteral("top"),
                                 QStringLiteral("camera"), QStringLiteral("count"), QStringLiteral("mode"),
                                 QStringLiteral("glow"),   QStringLiteral("tint"),  QStringLiteral("mask")};
        QHash<QString, qreal> widths;
        for (const QString& id : ids) {
            QQuickItem* const row = s.item(qPrintable(QStringLiteral("paramRow_") + id));
            QVERIFY2(row != nullptr, qPrintable(id));
            QCOMPARE(row->property("modified").toBool(), false);
            QVERIFY2(label(row) != nullptr, qPrintable(id));
            widths[id] = label(row)->width();
        }
        editor->setProperty("currentValues",
                            QVariantMap{{QStringLiteral("audio"), 0.139},
                                        {QStringLiteral("scale"), 0.139},
                                        {QStringLiteral("top"), 0.139},
                                        {QStringLiteral("camera"), 0.139},
                                        {QStringLiteral("count"), 7},
                                        {QStringLiteral("mode"), QStringLiteral("hard")},
                                        {QStringLiteral("glow"), true},
                                        {QStringLiteral("tint"), QStringLiteral("#FF405060")},
                                        {QStringLiteral("mask"), QStringLiteral("/packs/star.png")}});
        QTest::qWait(50);
        for (const QString& id : ids) {
            QQuickItem* const row = s.item(qPrintable(QStringLiteral("paramRow_") + id));
            QCOMPARE(row->property("modified").toBool(), true);
            if (!isDialog) {
                QVERIFY2(label(row)->width() < widths[id], qPrintable(id));
                continue;
            }
            // The button of the image has the name of the file, so its width changes with the value.
            if (id != QLatin1String("mask")) {
                QCOMPARE(label(row)->width(), widths[id]);
            }
            QVERIFY2(!label(row)->property("truncated").toBool(), qPrintable(id));
        }
    }

    void resetKeepsALockedValue()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* editor = scene.item("editor");
        editor->setProperty("lockedParams", QVariantMap{{QStringLiteral("count"), true}});
        QVERIFY(QMetaObject::invokeMethod(scene.item("resetParamsButton"), "clicked"));
        const QVariantMap defaults = editor->property("defaults").toMap();
        QCOMPARE(defaults.value(QStringLiteral("count")).toInt(), 7);
        QCOMPARE(defaults.value(QStringLiteral("speed")).toDouble(), 1.0);
        // The default of the image is no image, so its size goes too.
        QVERIFY(!defaults.contains(QStringLiteral("mask_svgSize")));
    }

    void randomizeKeepsTheSizeOfTheImage()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* editor = scene.item("editor");
        QVERIFY(QMetaObject::invokeMethod(scene.item("randomizeParamsButton"), "clicked"));
        const QVariantMap rolled = editor->property("randomized").toMap();
        QCOMPARE(rolled.value(QStringLiteral("mask")).toString(), QStringLiteral("/packs/shapes/star.svg"));
        QCOMPARE(rolled.value(QStringLiteral("mask_svgSize")).toInt(), 512);
    }

    void theSliderShowsTheValueInFull()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* slider = scene.item("paramSlider_speed");
        QVERIFY(slider);
        QCOMPARE(slider->property("decimals").toInt(), 2);
        QQuickItem* editor = scene.item("editor");
        const auto decimals = [editor](double step, double value, double from = 0) {
            int out = -1;
            QMetaObject::invokeMethod(editor, "_sliderDecimals", Q_RETURN_ARG(int, out), Q_ARG(double, step),
                                      Q_ARG(double, from), Q_ARG(double, value));
            return out;
        };
        QCOMPARE(decimals(1, 4), 0);
        QCOMPARE(decimals(1, 1.5), 1);
        QCOMPARE(decimals(0.1, 0.3), 1);
        QCOMPARE(decimals(0.1, 3 * 0.1), 1);
        QCOMPARE(decimals(0.05, 0.5), 2);
        QCOMPARE(decimals(0.001, 0.5), 3);
        // The steps start at the minimum.
        QCOMPARE(decimals(1, 3, 0.5), 1);
        QCOMPARE(decimals(0.01, 0.015, 0.005), 3);
        QCOMPARE(decimals(0.01, 0.006), 3);
    }

    void aSliderWithoutAStepFitsItsRange_data()
    {
        QTest::addColumn<double>("from");
        QTest::addColumn<double>("to");
        QTest::addColumn<double>("value");
        QTest::addColumn<double>("step");
        QTest::addColumn<int>("decimals");
        QTest::newRow("0.002 to 0.015") << 0.002 << 0.015 << 0.0071234 << 0.0001 << 4;
        QTest::newRow("0 to 0.5") << 0.0 << 0.5 << 0.1387 << 0.005 << 3;
        QTest::newRow("0 to 1") << 0.0 << 1.0 << 0.1387 << 0.01 << 2;
        QTest::newRow("0.1 to 1.1") << 0.1 << 1.1 << 0.1387 << 0.01 << 2;
        QTest::newRow("0 to 1.5") << 0.0 << 1.5 << 0.1387 << 0.01 << 2;
        QTest::newRow("0 to 2") << 0.0 << 2.0 << 0.1387 << 0.02 << 2;
        QTest::newRow("0 to 5") << 0.0 << 5.0 << 0.1387 << 0.05 << 2;
        QTest::newRow("0 to 9.99") << 0.0 << 9.99 << 0.1387 << 0.05 << 2;
        QTest::newRow("0 to 10") << 0.0 << 10.0 << 0.1387 << 0.1 << 1;
        QTest::newRow("0 to 2000") << 0.0 << 2000.0 << 12.5 << 20.0 << 0;
        QTest::newRow("-1 to 1") << -1.0 << 1.0 << -0.1387 << 0.02 << 2;
        QTest::newRow("-5 to -3") << -5.0 << -3.0 << -4.1387 << 0.02 << 2;
        QTest::newRow("0 to 0.005") << 0.0 << 0.005 << 0.0021234 << 0.00005 << 5;
        QTest::newRow("1 to 0") << 1.0 << 0.0 << 0.1387 << 0.01 << 2;
        QTest::newRow("empty") << 1.0 << 1.0 << 1.0 << 0.0 << 0;
    }

    /// Two steps never show the same number. The value of the file stays as it is until the user moves the slider.
    void aSliderWithoutAStepFitsItsRange()
    {
        QFETCH(double, from);
        QFETCH(double, to);
        QFETCH(double, value);
        QFETCH(double, step);
        QFETCH(int, decimals);
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* const editor = scene.item("editor");
        const QString id = QStringLiteral("speed");
        editor->setProperty("parameters",
                            QVariantList{QVariantMap{{QStringLiteral("id"), id},
                                                     {QStringLiteral("type"), QStringLiteral("float")},
                                                     {QStringLiteral("default"), value},
                                                     {QStringLiteral("min"), from},
                                                     {QStringLiteral("max"), to}}});
        editor->setProperty("currentValues", QVariantMap{{id, value}});
        QQuickItem* slider = nullptr;
        QTRY_VERIFY((slider = scene.item("paramSlider_speed")) != nullptr);
        QCOMPARE(slider->property("stepSize").toDouble(), step);
        QCOMPARE(slider->property("decimals").toInt(), decimals);
        QCOMPARE(slider->property("value").toDouble(), value);
        QCOMPARE(editor->property("changedId").toString(), QString());
        if (to > from) {
            const auto shown = [&](int count) {
                QVariant text;
                QMetaObject::invokeMethod(slider, "_text", Q_RETURN_ARG(QVariant, text),
                                          Q_ARG(QVariant, from + count * step));
                return text.toString();
            };
            for (int count = 0; count < 200; ++count) {
                QVERIFY2(shown(count) != shown(count + 1), qPrintable(shown(count)));
            }
            // One step is a change, also in a small range.
            QQuickItem* const row = scene.item("paramRow_speed");
            QVERIFY(row);
            QCOMPARE(row->property("modified").toBool(), false);
            editor->setProperty("currentValues", QVariantMap{{id, value + step}});
            QCOMPARE(row->property("modified").toBool(), true);
            // The last step ends at the maximum, also when it is shorter.
            editor->setProperty("currentValues", QVariantMap{{id, to - step / 3}});
            QVERIFY(QMetaObject::invokeMethod(slider, "accessibleIncreaseAction"));
            QCOMPARE(editor->property("changedId").toString(), id);
            QCOMPARE(editor->property("changedValue").toDouble(), to);
        }
    }

    void theNoiseOfACalculationIsNoChange()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* const editor = scene.item("editor");
        const QString id = QStringLiteral("speed");
        editor->setProperty("parameters",
                            QVariantList{QVariantMap{{QStringLiteral("id"), id},
                                                     {QStringLiteral("type"), QStringLiteral("float")},
                                                     {QStringLiteral("default"), 0.3},
                                                     {QStringLiteral("min"), 0.0},
                                                     {QStringLiteral("max"), 1.0}}});
        editor->setProperty("currentValues", QVariantMap{{id, 0.1 + 0.2}});
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = scene.item("paramRow_speed")) != nullptr);
        QCOMPARE(row->property("modified").toBool(), false);
    }

    void aWholeNumberHasAStepOfOne()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QCOMPARE(scene.item("paramSpin_count")->property("stepSize").toInt(), 1);
    }

    /// The width of the track depends on the decimals, so a drag keeps them.
    void aDragKeepsTheNumberOfDecimals()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        QQuickItem* slider = scene.item("paramSlider_speed");
        QVERIFY(slider);
        // A value between two steps, so only the value asks for a decimal.
        slider->setProperty("stepSize", 1);
        scene.item("editor")->setProperty("currentValues", QVariantMap{{QStringLiteral("speed"), 1.5}});
        QCOMPARE(slider->property("value").toDouble(), 1.5);
        QCOMPARE(slider->property("decimals").toInt(), 1);
        const auto at = [slider](double part) {
            return slider->mapToScene(QPointF(slider->width() * part, slider->height() / 2)).toPoint();
        };
        QTest::mousePress(scene.window, Qt::LeftButton, {}, at(0.3));
        QTRY_VERIFY(slider->property("pressed").toBool());
        slider->setProperty("value", slider->property("from"));
        QCOMPARE(slider->property("decimals").toInt(), 1);
        QTest::mouseRelease(scene.window, Qt::LeftButton, {}, at(0.3));
        QTRY_VERIFY(!slider->property("pressed").toBool());
    }

    void returnInANumberFieldStaysInTheField()
    {
        Scene scene(kEditor);
        QVERIFY(scene.ready());
        scene.window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(scene.window));
        QQuickItem* spin = scene.item("paramSpin_count");
        QVERIFY(spin);
        auto* input = spin->property("contentItem").value<QQuickItem*>();
        QVERIFY(input);
        input->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(input, "selectAll"));
        QTest::keyClick(scene.window, Qt::Key_5);
        QTest::keyClick(scene.window, Qt::Key_Return);
        QQuickItem* editor = scene.item("editor");
        QCOMPARE(editor->property("changedId").toString(), QStringLiteral("count"));
        QCOMPARE(editor->property("changedValue").toInt(), 5);
        QCOMPARE(scene.root->property("returns").toInt(), 0);
    }

    void thePresetButtonsSayWhatTheyChange()
    {
        Scene scene(R"(
            PresetRow {
                objectName: "presets"
                width: 700
                packId: "pack"
                presetId: "calm"
                presetBridge: QtObject {
                    signal presetsChanged(string packId)
                    signal presetWriteFailed(string reason)
                    function presetsFor(pack: string): var { return [{ "id": "calm", "name": "Calm", "readOnly": false }]; }
                    function presetParams(pack: string, id: string): var { return { "speed": 1 }; }
                    function canUsePresetName(name: string): bool { return true; }
                }
                currentValues: ({ "speed": 2 })
                deltas: ({ "speed": 2 })
            }
        )");
        QVERIFY(scene.ready());
        const QHash<QString, QString> expected{
            {QStringLiteral("updatePresetButton"),
             QStringLiteral("Save these values into the preset, for everything using it")},
            {QStringLiteral("renamePresetButton"), QString()},
            {QStringLiteral("deletePresetButton"), QString()},
            {QStringLiteral("savePresetButton"), QString()},
            {QStringLiteral("revertPresetButton"), QString()},
        };
        for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
            QQuickItem* button = findItem(scene.window->contentItem(), it.key());
            QVERIFY2(button, qPrintable(it.key()));
            QTRY_VERIFY2(button->isVisible(), qPrintable(it.key()));
            QObject* tip = button->findChild<QObject*>(QStringLiteral("hoverTip"));
            QVERIFY2(tip, qPrintable(it.key()));
            const QString text = tip->property("text").toString();
            QVERIFY2(!text.isEmpty(), qPrintable(it.key()));
            QCOMPARE(text, it.value().isEmpty() ? button->property("text").toString() : it.value());
            scene.hover(button);
            QTRY_VERIFY2(tip->property("visible").toBool(), qPrintable(it.key()));
        }

        QQuickItem* row = scene.item("presets");
        row->setProperty("deltas", QVariantMap{});
        row->setProperty("inheritedDeltas", QVariantMap{{QStringLiteral("speed"), 2}});
        row->setProperty("inheritedFrom", QStringLiteral("Window open"));
        QQuickItem* revert = scene.item("revertInheritedPresetButton");
        QVERIFY(revert);
        QTRY_VERIFY(revert->isVisible());
        QCOMPARE(revert->property("tip").toString(),
                 QStringLiteral("Remove the edits on Window open. Then Window open and every event that inherits from "
                                "it use the values of the preset."));
    }

    void theRemoveButtonOfAPresetHasATooltip()
    {
        Scene scene(R"(
            PresetListEditor {
                width: 600
                presets: "0.5,0.7"
                commit: list => {}
                cardName: "%1% preset"
                removeName: "Remove the %1% preset"
                addValueName: "New preset"
                addName: "Add the preset"
                maxEntries: 16
            }
        )");
        QVERIFY(scene.ready());
        QQuickItem* button = scene.item("removePresetButton_0");
        QVERIFY(button);
        QObject* tip = button->findChild<QObject*>(QStringLiteral("hoverTip"));
        QVERIFY(tip);
        QCOMPARE(tip->property("text").toString(), QStringLiteral("Remove the 50% preset"));
        scene.hover(button);
        QTRY_VERIFY(tip->property("visible").toBool());
        QTest::mouseMove(scene.window, QPoint(1, scene.window->height() - 1));
        QTRY_VERIFY(!tip->property("visible").toBool());

        // The keyboard focus shows it too.
        scene.window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(scene.window));
        button->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(tip->property("visible").toBool());
    }

    void theCurvePreviewSaysThatItReplays()
    {
        Scene scene(R"(EasingPreview { objectName: "preview"; width: 400; curve: "0.25,0.10,0.25,1.00" })");
        QVERIFY(scene.ready());
        QObject* tip = scene.root->findChild<QObject*>(QStringLiteral("easingPreviewTip"));
        QQuickItem* area = scene.item("easingDragArea");
        QVERIFY(tip);
        QVERIFY(area);
        QCOMPARE(tip->property("text").toString(),
                 QStringLiteral("Drag control points to customize the animation curve. Click to replay."));
        scene.hover(area);
        QTRY_VERIFY(tip->property("visible").toBool());
        const QPoint at = area->mapToScene(QPointF(area->width() / 2, area->height() / 2)).toPoint();
        QTest::mousePress(scene.window, Qt::LeftButton, {}, at);
        QTRY_VERIFY(!tip->property("visible").toBool());
        QTest::mouseRelease(scene.window, Qt::LeftButton, {}, at);
        scene.item("preview")->setProperty("curve", QStringLiteral("bounce-out"));
        QTRY_COMPARE(tip->property("text").toString(), QStringLiteral("Click to replay the animation preview."));
    }
};

QTEST_MAIN(TestShaderParamsEditor)
#include "test_shader_params_editor.moc"
