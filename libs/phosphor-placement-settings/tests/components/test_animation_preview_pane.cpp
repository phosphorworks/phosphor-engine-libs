// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_animation_preview_pane.cpp
 * @brief The live preview of an animation pack follows the user's edits: a
 *        changed value shows at once, the animation plays again after the last
 *        change, the timing is the timing of the event, and another pack gets a
 *        new shader item.
 *
 * The preview controller is a stand-in that records the calls, so the test
 * needs no pack and no GPU.
 */

#include <QDeadlineTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>

#include <algorithm>
#include <memory>

namespace {

const QByteArray kScene = R"(
import QtQuick
import org.phosphor.placementsettings
Window {
    id: window
    width: 600
    height: 400
    visible: true
    property alias pane: pane
    property alias log: log
    QtObject {
        id: log
        property int previewRevision: 0
        property var audioSpectrum: []
        property bool audioVisualizerEnabled: true
        property string eventClass: "%1"
        property var shader: null
        property string configuredPack: ""
        property int configures: 0
        property int legs: 0
        property bool reversed: false
        property bool keptSeed: false
        property var lastParams: ({})
        function packInfo(packId) { return { "valid": packId !== "missing", "eventClass": eventClass }; }
        function wallpaperPath() { return ""; }
        function setSceneColors(a, b, c, d, e) {}
        function bindClassTextures(item, cls) {}
        function syncPreviewGeometry() {}
        function driveTransitionState(item, state) {}
        function driveMoveState() {}
        function driveFrameClock(item, dt) {}
        function configurePreviewItem(item, packId, params) {
            shader = item;
            configuredPack = packId;
            configures += 1;
            lastParams = params;
            return true;
        }
        function startLeg(item, reverse, keepSeed) { legs += 1; reversed = reverse; keptSeed = keepSeed === true; }
        function updatePreviewParams(item, packId, params) {
            const changed = JSON.stringify(params) !== JSON.stringify(lastParams);
            lastParams = params;
            return changed;
        }
        function legDurationMs(curve, nominal) { return curve === "spring" ? 5000 : nominal; }
        // A curve that waits at a quarter, so the test sees that the pane uses it.
        function legProgress(curve, t) { return t <= 0 || t >= 1 ? t : 0.25; }
    }
    AnimationPreviewPane {
        id: pane
        anchors.fill: parent
        previewController: log
        packId: "first"
        active: true
        liveParams: ({ "amount": 1 })
    }
}
)";

struct Scene
{
    QQmlEngine engine;
    std::unique_ptr<QObject> root;
    QObject* pane = nullptr;
    QObject* log = nullptr;

    explicit Scene(const QByteArray& eventClass = "appearance")
    {
        QQmlComponent component(&engine);
        QByteArray source = kScene;
        source.replace("%1", eventClass);
        component.setData(source, QUrl(QStringLiteral("qrc:/test_animation_preview_pane.qml")));
        root.reset(component.create());
        if (!root) {
            qWarning().noquote() << component.errorString();
            return;
        }
        pane = root->property("pane").value<QObject*>();
        log = root->property("log").value<QObject*>();
    }

    bool ready() const
    {
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        return window != nullptr && QTest::qWaitForWindowExposed(window) && QTest::qWaitFor([this] {
                   return log->property("configures").toInt() == 1;
               });
    }

    /// The item that plays the loop.
    QQuickItem* field() const
    {
        const auto* shader = qobject_cast<QQuickItem*>(log->property("shader").value<QObject*>());
        return shader != nullptr ? shader->parentItem() : nullptr;
    }

    int leg() const
    {
        return field() != nullptr ? field()->property("leg").toInt() : -1;
    }

    bool holding() const
    {
        return field() != nullptr && field()->property("holding").toBool();
    }

    bool edited() const
    {
        return pane->property("_edited").toBool();
    }

    void setAmount(double amount) const
    {
        pane->setProperty("liveParams", QVariantMap{{QStringLiteral("amount"), amount}});
    }

    double time() const
    {
        const auto* shader = log->property("shader").value<QObject*>();
        return shader != nullptr ? shader->property("iTime").toDouble() : -1.0;
    }

    /// How far the current leg is, 0 to 1. A reversed leg runs from 1 to 0.
    double progress() const
    {
        return log->property("reversed").toBool() ? 1.0 - time() : time();
    }

    /// The place of the dragged window, -1 to 1.
    double glide() const
    {
        const auto* shader = qobject_cast<QQuickItem*>(log->property("shader").value<QObject*>());
        const auto siblings = shader != nullptr ? shader->parentItem()->childItems() : QList<QQuickItem*>();
        for (const QQuickItem* item : siblings) {
            const QVariant value = item->property("glide");
            if (value.isValid()) {
                return value.toDouble();
            }
        }
        return 0.0;
    }

    int legs() const
    {
        return log->property("legs").toInt();
    }
};

} // namespace

class TestAnimationPreviewPane : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void anEditShowsAtOnceAndThenTheLoopPlaysAgain()
    {
        Scene scene;
        QVERIFY(scene.ready());

        // A slow machine must not end the hold between two changes.
        scene.pane->setProperty("editHold", 60000);
        scene.setAmount(2);
        QCOMPARE(scene.progress(), 0.3);

        // More changes, as in a drag, stay on the same leg, and the time moves through the first part of it.
        const int held = scene.legs();
        qreal lowest = 1.0;
        qreal highest = 0.0;
        const QDeadlineTimer deadline(20000);
        for (int i = 3; (lowest >= 0.15 || highest <= 0.5) && !deadline.hasExpired(); ++i) {
            QTest::qWait(25);
            scene.setAmount(i);
            lowest = std::min(lowest, scene.progress());
            highest = std::max(highest, scene.progress());
        }
        QCOMPARE(scene.legs(), held);
        QVERIFY2(lowest >= 0.02 && lowest < 0.15, qPrintable(QString::number(lowest)));
        QVERIFY2(highest <= 0.65 && highest > 0.5, qPrintable(QString::number(highest)));

        scene.pane->setProperty("editHold", 400);
        scene.setAmount(-1);
        // After the last change, the animation plays from its start, on the same pattern.
        QTRY_COMPARE_WITH_TIMEOUT(scene.legs(), held + 1, 2000);
        QCOMPARE(scene.log->property("reversed").toBool(), false);
        QCOMPARE(scene.log->property("keptSeed").toBool(), true);
        QTRY_VERIFY_WITH_TIMEOUT(scene.time() > 0.5, 3000);
    }

    void anEditOfADesktopSwitchHoldsTheMiddle()
    {
        Scene scene("desktop");
        QVERIFY(scene.ready());
        scene.pane->setProperty("editHold", 60000);
        scene.setAmount(2);
        QCOMPARE(scene.time(), 0.5);
        QTest::qWait(200);
        QVERIFY(scene.holding());
        QCOMPARE(scene.time(), 0.5);
        scene.setAmount(3);
        QCOMPARE(scene.time(), 0.5);
    }

    void aRepeatedWriteOfTheSameValuesIsNotAnEdit()
    {
        Scene scene;
        QVERIFY(scene.ready());
        const int before = scene.legs();
        scene.setAmount(1);
        QVERIFY(!scene.holding());
        QVERIFY(!scene.edited());
        QCOMPARE(scene.legs(), before);
        QCOMPARE(scene.log->property("keptSeed").toBool(), false);
    }

    void anotherPackGetsANewShaderItem()
    {
        Scene scene;
        QVERIFY(scene.ready());
        scene.setAmount(2);
        scene.pane->setProperty("packId", QStringLiteral("second"));
        QTRY_COMPARE(scene.log->property("configuredPack").toString(), QStringLiteral("second"));
        QCOMPARE(scene.log->property("configures").toInt(), 2);
        // The pattern of the new pack is free again.
        QCOMPARE(scene.log->property("keptSeed").toBool(), false);
    }

    void theLoopHasTheLengthOfTheEvent()
    {
        Scene scene;
        QVERIFY(scene.ready());
        scene.pane->setProperty("curve", QStringLiteral("0.33,1.00,0.68,1.00"));
        scene.pane->setProperty("duration", 100);
        // A change of the timing is an edit too.
        QCOMPARE(scene.progress(), 0.3);
        const int held = scene.legs();
        QTRY_VERIFY_WITH_TIMEOUT(scene.legs() > held, 2000);
        // The neutral ease takes 1200 ms, so only the duration of the event is complete here.
        QTRY_COMPARE_WITH_TIMEOUT(scene.time(), 1.0, 1000);
    }

    void theLoopUsesTheCurveOfTheEvent()
    {
        Scene scene;
        QVERIFY(scene.ready());
        scene.pane->setProperty("curve", QStringLiteral("spring"));
        const int held = scene.legs();
        QTRY_COMPARE_WITH_TIMEOUT(scene.legs(), held + 1, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(scene.time(), 0.25, 2000);
        // The neutral ease takes 1200 ms, and this spring takes longer.
        QTest::qWait(1500);
        QCOMPARE(scene.time(), 0.25);
        QCOMPARE(scene.legs(), held + 1);
    }

    void onlyTheTimingThatPlaysIsAnEdit()
    {
        Scene drag("move");
        QVERIFY(drag.ready());
        drag.pane->setProperty("curve", QStringLiteral("0.33,1.00,0.68,1.00"));
        drag.pane->setProperty("duration", 900);
        QVERIFY(!drag.edited());

        // The length of a spring does not depend on the duration.
        Scene spring;
        QVERIFY(spring.ready());
        spring.pane->setProperty("editHold", 0);
        spring.pane->setProperty("curve", QStringLiteral("spring"));
        QVERIFY(spring.holding());
        QTRY_VERIFY(!spring.holding());
        spring.pane->setProperty("duration", 900);
        QVERIFY(!spring.holding());
    }

    void aPackAfterAMissingPackStartsWithItsOwnValues()
    {
        Scene scene;
        QVERIFY(scene.ready());
        scene.pane->setProperty("packId", QStringLiteral("missing"));
        QCoreApplication::processEvents();
        QCOMPARE(scene.log->property("configures").toInt(), 1);
        // The host writes the pack first and its values after it.
        scene.pane->setProperty("packId", QStringLiteral("second"));
        scene.setAmount(7);
        QTRY_COMPARE(scene.log->property("configures").toInt(), 2);
        QCOMPARE(scene.log->property("lastParams").toMap().value(QStringLiteral("amount")).toInt(), 7);
        QVERIFY(!scene.holding());
        QVERIFY(!scene.edited());
    }

    void aHoldEndsWhileTheWindowHasNoFocus()
    {
        Scene scene;
        QVERIFY(scene.ready());
        scene.setAmount(2);
        QVERIFY(scene.holding());
        scene.pane->setProperty("animating", false);
        const int held = scene.legs();
        QTRY_VERIFY_WITH_TIMEOUT(!scene.holding(), 2000);
        QCOMPARE(scene.legs(), held);
        scene.pane->setProperty("animating", true);
        QCOMPARE(scene.legs(), held + 1);
    }

    void anEditBetweenTwoDragsStartsTheNextDrag()
    {
        Scene scene("move");
        QVERIFY(scene.ready());
        // The first movement ends at 1, and the pause after it takes 650 ms.
        QTRY_VERIFY_WITH_TIMEOUT(scene.leg() == 0 && qFuzzyCompare(scene.glide(), 1.0), 9000);
        scene.setAmount(2);
        QCOMPARE(scene.leg(), 1);
        // During the movement, the value is on the screen already, so the movement continues.
        scene.setAmount(3);
        QCOMPARE(scene.leg(), 1);
        // A drag is one leg, so its frame counter does not start again.
        QCOMPARE(scene.legs(), 0);
    }

    void eachEventClassPlaysItsLoop_data()
    {
        QTest::addColumn<QByteArray>("eventClass");
        for (const char* name : {"appearance", "desktop", "geometry", "tab", "move", "strip"}) {
            QTest::newRow(name) << QByteArray(name);
        }
    }

    void eachEventClassPlaysItsLoop()
    {
        QFETCH(QByteArray, eventClass);
        Scene scene(eventClass);
        QVERIFY(scene.ready());
        if (eventClass == "move") {
            QTRY_COMPARE_WITH_TIMEOUT(scene.leg(), 1, 4000);
            QTRY_COMPARE_WITH_TIMEOUT(scene.leg(), 0, 4000);
            return;
        }
        QVERIFY(scene.legs() > 0);
        const int first = scene.legs();
        QTRY_VERIFY_WITH_TIMEOUT(scene.legs() > first, 4000);
    }
};

QTEST_MAIN(TestAnimationPreviewPane)
#include "test_animation_preview_pane.moc"
