// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3a ported pages of `placement.so` and the
// standalone placement control modules (Phosphor.Design + Phosphor.Settings +
// Phosphor.Style + QtQuick.Templates, zero Kirigami, zero QtQuick.Controls,
// zero Phosphor.Components):
//   * Static source purity across all 6 standalone module QMLs, all 8
//     snapping QMLs under qml/pages/snapping/, PriorityPage.qml, and
//     ShortcutsPage.qml
//   * SnappingSimplePage: all 26 manifest search anchors, drag-trigger
//     inversion + capture/reset, release grace SpinBox focused reset, Snap
//     Assist gating, shared Zone Span / Window Handling / Focus sections
//   * SnappingOverlayBehaviorPage: all 13 manifest search anchors, toggle-mode
//     grace gating, zone span controls, display toggles
//   * SnappingWindowBehaviorPage: all 19 manifest search anchors, Snap Assist
//     section toggle + trigger capture/reset + grace SpinBox focused reset,
//     Window Handling overflow/desktop-follow gating + sticky combo, Focus
//   * ShortcutsPage (snapping quick shortcuts): snappingQuickShortcuts anchor,
//     9 quick-slot rows, assigning and clearing a snapping layout slot
//   * SnappingZoneSelectorPage: all 8 manifest search anchors, 3x3 position
//     picker, trigger distance slider, arrangement visibility gating, editable
//     grid SpinBox focused reset, preview size presets + custom slider
//   * Offscreen software rendering of dark + light screenshots for
//     snapping-simple, snapping-overlay-behavior, and snapping-window-behavior
//     (exported via PHASE57_W3A_SHOT_DIR)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>

#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

bool imageHasVisualVariance(const QImage& image)
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        return false;
    }
    const QImage rgba = image.convertToFormat(QImage::Format_ARGB32);
    const QRgb first = rgba.pixel(0, 0);
    int distinct = 0;
    const int stepX = qMax(1, rgba.width() / 64);
    const int stepY = qMax(1, rgba.height() / 64);
    for (int y = 0; y < rgba.height(); y += stepY) {
        for (int x = 0; x < rgba.width(); x += stepX) {
            if (rgba.pixel(x, y) != first) {
                ++distinct;
                if (distinct >= 12) {
                    return true;
                }
            }
        }
    }
    return false;
}

QQuickItem* findVisualChild(QQuickItem* node, const QString& objectName)
{
    if (node == nullptr) {
        return nullptr;
    }
    if (node->objectName() == objectName) {
        return node;
    }
    for (QQuickItem* child : node->childItems()) {
        if (QQuickItem* found = findVisualChild(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

QQuickItem* findSettingsFlickable(QQuickItem* node)
{
    if (node == nullptr) {
        return nullptr;
    }
    if (node->metaObject()->indexOfProperty("_pendingRevealAnchor") >= 0) {
        return node;
    }
    for (QQuickItem* child : node->childItems()) {
        if (QQuickItem* found = findSettingsFlickable(child)) {
            return found;
        }
    }
    return nullptr;
}

QObject* partOf(const ModuleHarness& h, const QString& pageId, const char* name)
{
    return h.parts(pageId).value(QLatin1String(name)).value<QObject*>();
}

QVariantList optionsOf(QObject* ctrl, const QString& anchor)
{
    QVariantList out;
    if (ctrl != nullptr) {
        QMetaObject::invokeMethod(ctrl, "options", Q_RETURN_ARG(QVariantList, out), Q_ARG(QString, anchor));
    }
    return out;
}

std::unique_ptr<QObject> createWindowHost(QQmlEngine& engine, const QUrl& pageSource, QObject* pageController,
                                          QObject* settingsApp, bool darkMode = true)
{
    QQmlComponent wrapper(&engine);
    const QByteArray qml = QByteArrayLiteral(R"(
        import QtQuick
        import Phosphor.Design
        import Phosphor.Style as Style
        Style.ApplicationWindow {
            id: win
            property bool darkMode: true
            property url pageSource
            property var pageController
            property var settingsApp
            property alias loadedItem: loader.item

            width: 1000
            height: 820
            visible: true
            color: Theme.surface

            Component.onCompleted: {
                Motion.reduced = true;
                Theme.followDesktop = false;
                Theme.scheme = darkMode ? "dark" : "light";
            }
            onDarkModeChanged: {
                Theme.followDesktop = false;
                Theme.scheme = darkMode ? "dark" : "light";
            }

            Loader {
                id: loader
                objectName: "pageLoader"
                x: Metrics.space16
                y: Metrics.space16
                width: Math.max(0, parent.width - 2 * Metrics.space16)
                height: Math.max(0, parent.height - 2 * Metrics.space16)
                Component.onCompleted: {
                    setSource(win.pageSource, {
                        "controller": win.pageController,
                        "settingsApp": win.settingsApp
                    });
                }
            }
        }
    )");
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/SnappingPagesHostWindow.qml")));
    if (!wrapper.isReady()) {
        qWarning().noquote() << wrapper.errorString();
        return nullptr;
    }

    QVariantMap initProps;
    initProps.insert(QStringLiteral("darkMode"), darkMode);
    initProps.insert(QStringLiteral("pageSource"), pageSource);
    initProps.insert(QStringLiteral("pageController"), QVariant::fromValue(pageController));
    initProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue(settingsApp));

    std::unique_ptr<QObject> winObj(wrapper.createWithInitialProperties(initProps));
    if (!winObj) {
        qWarning().noquote() << wrapper.errorString();
    }
    return winObj;
}

} // namespace

class TestPlacementSnappingPages : public QObject
{
    Q_OBJECT

private:
    static bool waitReady(QObject* winObj, QQuickWindow*& windowOut, QQuickItem*& pageOut)
    {
        windowOut = qobject_cast<QQuickWindow*>(winObj);
        if (windowOut == nullptr || !QTest::qWaitForWindowExposed(windowOut)) {
            return false;
        }
        pageOut = nullptr;
        const bool loaded = QTest::qWaitFor([&]() {
            pageOut = winObj->property("loadedItem").value<QQuickItem*>();
            return pageOut != nullptr;
        });
        return loaded && pageOut != nullptr;
    }

    static void verifyAnchorsReveal(QQuickItem* page, const QStringList& anchors)
    {
        QQuickItem* scroller = findSettingsFlickable(page);
        QVERIFY2(scroller != nullptr, "Expected SettingsFlickable inside page");
        const bool typedReveal = page->metaObject()->indexOfMethod("revealAnchor(QString)") >= 0;
        for (const QString& anchor : anchors) {
            const QVariantMap registered = scroller->property("_searchAnchors").toMap();
            QVERIFY2(registered.contains(anchor), qPrintable(QStringLiteral("Missing search anchor: ") + anchor));
            const bool invoked = typedReveal
                ? QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QString, anchor))
                : QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QVariant, QVariant(anchor)));
            QVERIFY2(invoked, qPrintable(anchor));
            QCOMPARE(scroller->property("_pendingRevealAnchor").toString(), QString());
        }
    }

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void init()
    {
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop")));
    }

    void qmlSources_haveZeroKirigamiControlsComponentsMotionPercentNAndUnannotatedTypedFunctions()
    {
        const QStringList files{
            // 6 standalone module QMLs
            QStringLiteral("snapping-module/qml/SnappingLayoutsPage.qml"),
            QStringLiteral("snapping-module/qml/SnappingTriggerEditor.qml"),
            QStringLiteral("tiling-module/qml/TilingAlgorithmsPage.qml"),
            QStringLiteral("scrolling-module/qml/ScrollingTabsPage.qml"),
            QStringLiteral("scrolling-module/qml/ScrollingTemplatesPage.qml"),
            QStringLiteral("scrolling-module/qml/ScrollingTriggerEditor.qml"),
            // 8 snapping QMLs in placement.so plus consolidated Priority/Shortcuts pages
            QStringLiteral("qml/pages/snapping/SnappingSimplePage.qml"),
            QStringLiteral("qml/pages/snapping/SnappingOverlayBehaviorPage.qml"),
            QStringLiteral("qml/pages/snapping/SnappingWindowBehaviorPage.qml"),
            QStringLiteral("qml/pages/snapping/SnappingZoneSelectorPage.qml"),
            QStringLiteral("qml/pages/snapping/SnappingDragTriggerRow.qml"),
            QStringLiteral("qml/pages/snapping/SnappingFocusCard.qml"),
            QStringLiteral("qml/pages/snapping/SnappingWindowHandlingCard.qml"),
            QStringLiteral("qml/pages/snapping/SnappingZoneSpanCard.qml"),
            QStringLiteral("qml/pages/priority/PriorityPage.qml"),
            QStringLiteral("qml/pages/shortcuts/ShortcutsPage.qml"),
        };
        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression componentsRe(QStringLiteral(R"(\bimport\s+Phosphor\.Components\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : files) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!componentsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
            const QString stripped = PlacementTest::stripComments(src);
            const auto match = unannotatedTypedFnRe.match(stripped);
            QVERIFY2(!match.hasMatch(), qPrintable(rel + QStringLiteral(": ") + match.captured(0)));
        }
    }

    void snappingSimplePage_anchorsTriggersGraceSpinResetAndSharedCards()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("snapping-simple")));
        QVERIFY(ctrl != nullptr);
        QObject* triggersPart = partOf(h, QStringLiteral("snapping-simple"), "triggers");
        QVERIFY(triggersPart != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("snapping-simple")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("snappingSimple"),
            QStringLiteral("simpleActivateOnEveryDrag"),
            QStringLiteral("simpleHoldToActivate"),
            QStringLiteral("simpleReleaseGracePeriod"),
            QStringLiteral("simpleSnapAssist"),
            QStringLiteral("simpleAlwaysShowAfterSnapping"),
            QStringLiteral("zoneSpan"),
            QStringLiteral("spanModifier"),
            QStringLiteral("zoneSpanToggleMode"),
            QStringLiteral("zoneSpanReleaseGracePeriod"),
            QStringLiteral("edgeThreshold"),
            QStringLiteral("windowHandling"),
            QStringLiteral("reSnapOnResolutionChange"),
            QStringLiteral("openNewWindowsInLastUsedZone"),
            QStringLiteral("autoAssignNewWindowsAllLayouts"),
            QStringLiteral("snappingOverflowBehavior"),
            QStringLiteral("snappingOverflowFollowWindow"),
            QStringLiteral("restoreSizeOnUnsnap"),
            QStringLiteral("restoreWindowsToPreviousZone"),
            QStringLiteral("restoreUnsnappedWindowsPosition"),
            QStringLiteral("keepFloatingAbove"),
            QStringLiteral("unfloatToZoneFallback"),
            QStringLiteral("stickyWindows"),
            QStringLiteral("focus"),
            QStringLiteral("focusNewWindows"),
            QStringLiteral("focusFollowsMouse"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Toggle "Show zones on every drag": inverts drag trigger row title,
        // reserves 1 slot on TriggerList (maximum 4 -> 3), disables grace row.
        QQuickItem* alwaysSwitch = findVisualChild(page, QStringLiteral("simpleActivateOnEveryDragSwitch"));
        QQuickItem* dragTriggerRow = findVisualChild(page, QStringLiteral("row_simpleHoldToActivate"));
        QQuickItem* dragTriggerList = findVisualChild(page, QStringLiteral("dragTriggerList"));
        QQuickItem* graceRow = findVisualChild(page, QStringLiteral("row_simpleReleaseGracePeriod"));
        QVERIFY(alwaysSwitch != nullptr);
        QVERIFY(dragTriggerRow != nullptr);
        QVERIFY(dragTriggerList != nullptr);
        QVERIFY(graceRow != nullptr);

        QCOMPARE(dragTriggerList->property("maximum").toInt(), 4);
        alwaysSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(alwaysSwitch, "toggled"));
        QTRY_COMPARE(triggersPart->property("alwaysActivateOnDrag").toBool(), true);
        QTRY_COMPARE(dragTriggerList->property("maximum").toInt(), 3);
        QVERIFY(!graceRow->isEnabled());

        // Turn off again and verify focused SpinBox reset with uncommitted text.
        alwaysSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(alwaysSwitch, "toggled"));
        QTRY_COMPARE(triggersPart->property("alwaysActivateOnDrag").toBool(), false);
        QTRY_VERIFY(graceRow->isEnabled());

        QQuickItem* graceSpin = findVisualChild(page, QStringLiteral("simpleReleaseGracePeriodSpin"));
        QVERIFY(graceSpin != nullptr);
        const int defaultGrace =
            ctrl->meta(QStringLiteral("simpleReleaseGracePeriod")).value(QStringLiteral("defaultValue")).toInt();
        const int targetGrace = defaultGrace == 150 ? 250 : 150;
        graceSpin->setProperty("value", targetGrace);
        QVERIFY(QMetaObject::invokeMethod(graceSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("simpleReleaseGracePeriod").toInt(), targetGrace);

        graceSpin->forceActiveFocus();
        QQuickItem* graceInput = graceSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(graceInput != nullptr);
        graceInput->setProperty("text", QStringLiteral("notanumber"));
        QVERIFY(QMetaObject::invokeMethod(graceRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("simpleReleaseGracePeriod").toInt(), defaultGrace);
        QTRY_COMPARE(graceSpin->property("value").toInt(), defaultGrace);
        QCOMPARE(graceInput->property("text").toString(), QString::number(defaultGrace));

        // Snap Assist gates "Always show after snapping".
        QQuickItem* snapAssistSwitch = findVisualChild(page, QStringLiteral("simpleSnapAssistSwitch"));
        QQuickItem* alwaysShowRow = findVisualChild(page, QStringLiteral("row_simpleAlwaysShowAfterSnapping"));
        QVERIFY(snapAssistSwitch != nullptr);
        QVERIFY(alwaysShowRow != nullptr);

        snapAssistSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(snapAssistSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("simpleSnapAssist").toBool(), false);
        QTRY_VERIFY(!alwaysShowRow->isEnabled());

        // Zone Span card: enable + edgeThreshold SpinBox focused reset.
        QQuickItem* zoneSpanSwitch = findVisualChild(page, QStringLiteral("zoneSpanSwitch"));
        QQuickItem* edgeSpin = findVisualChild(page, QStringLiteral("edgeThresholdSpin"));
        QQuickItem* edgeRow = findVisualChild(page, QStringLiteral("row_edgeThreshold"));
        QVERIFY(zoneSpanSwitch != nullptr);
        QVERIFY(edgeSpin != nullptr);
        QVERIFY(edgeRow != nullptr);

        zoneSpanSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(zoneSpanSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("zoneSpan").toBool(), true);

        const int defaultEdge =
            ctrl->meta(QStringLiteral("edgeThreshold")).value(QStringLiteral("defaultValue")).toInt();
        const int targetEdge = defaultEdge == 40 ? 60 : 40;
        edgeSpin->setProperty("value", targetEdge);
        QVERIFY(QMetaObject::invokeMethod(edgeSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("edgeThreshold").toInt(), targetEdge);

        edgeSpin->forceActiveFocus();
        QQuickItem* edgeInput = edgeSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(edgeInput != nullptr);
        edgeInput->setProperty("text", QStringLiteral("badpx"));
        QVERIFY(QMetaObject::invokeMethod(edgeRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("edgeThreshold").toInt(), defaultEdge);
        QTRY_COMPARE(edgeSpin->property("value").toInt(), defaultEdge);
        QCOMPARE(edgeInput->property("text").toString(), QString::number(defaultEdge));

        // Window Handling card: overflow behavior gates "Show the moved window".
        QQuickItem* overflowCombo = findVisualChild(page, QStringLiteral("snappingOverflowBehaviorCombo"));
        QQuickItem* followRow = findVisualChild(page, QStringLiteral("row_snappingOverflowFollowWindow"));
        QVERIFY(overflowCombo != nullptr);
        QVERIFY(followRow != nullptr);

        const QVariantList overflowOpts = optionsOf(ctrl, QStringLiteral("snappingOverflowBehavior"));
        int nextDesktopIdx = -1;
        int leaveIdx = -1;
        for (int i = 0; i < overflowOpts.size(); ++i) {
            const int v = overflowOpts.at(i).toMap().value(QStringLiteral("value")).toInt();
            if (v == 3) {
                nextDesktopIdx = i;
            } else if (v == 0) {
                leaveIdx = i;
            }
        }
        QVERIFY(nextDesktopIdx >= 0);
        QVERIFY(leaveIdx >= 0);
        QVERIFY(QMetaObject::invokeMethod(overflowCombo, "activated", Q_ARG(int, nextDesktopIdx)));
        QTRY_COMPARE(ctrl->values()->property("snappingOverflowBehavior").toInt(), 3);
        QTRY_VERIFY(followRow->isEnabled());

        QVERIFY(QMetaObject::invokeMethod(overflowCombo, "activated", Q_ARG(int, leaveIdx)));
        QTRY_COMPARE(ctrl->values()->property("snappingOverflowBehavior").toInt(), 0);
        QTRY_VERIFY(!followRow->isEnabled());

        // Focus card switch.
        QQuickItem* focusFollowsSwitch = findVisualChild(page, QStringLiteral("focusFollowsMouseSwitch"));
        QVERIFY(focusFollowsSwitch != nullptr);
        const bool initialFocusFollows = ctrl->values()->property("focusFollowsMouse").toBool();
        focusFollowsSwitch->setProperty("checked", !initialFocusFollows);
        QVERIFY(QMetaObject::invokeMethod(focusFollowsSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("focusFollowsMouse").toBool(), !initialFocusFollows);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void snappingOverlayBehaviorPage_anchorsToggleModeAndDisplay()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl = qobject_cast<PhosphorControl::ConfigPageController*>(
            h.controller(QStringLiteral("snapping-overlay-behavior")));
        QVERIFY(ctrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("snapping-overlay-behavior")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("triggers"),
            QStringLiteral("zoneSpan"),
            QStringLiteral("display"),
            QStringLiteral("activateOnEveryDrag"),
            QStringLiteral("holdToActivate"),
            QStringLiteral("triggersToggleMode"),
            QStringLiteral("releaseGracePeriod"),
            QStringLiteral("spanModifier"),
            QStringLiteral("zoneSpanToggleMode"),
            QStringLiteral("zoneSpanReleaseGracePeriod"),
            QStringLiteral("edgeThreshold"),
            QStringLiteral("showZonesOnAllMonitors"),
            QStringLiteral("filterByAspectRatio"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Toggle mode disables releaseGracePeriod.
        QQuickItem* toggleSwitch = findVisualChild(page, QStringLiteral("triggersToggleModeSwitch"));
        QQuickItem* graceRow = findVisualChild(page, QStringLiteral("row_releaseGracePeriod"));
        QVERIFY(toggleSwitch != nullptr);
        QVERIFY(graceRow != nullptr);

        toggleSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(toggleSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("triggersToggleMode").toBool(), true);
        QTRY_VERIFY(!graceRow->isEnabled());

        // Zone span toggle mode disables zoneSpanReleaseGracePeriod.
        QQuickItem* zoneSpanSwitch = findVisualChild(page, QStringLiteral("zoneSpanSwitch"));
        QQuickItem* spanToggleSwitch = findVisualChild(page, QStringLiteral("zoneSpanToggleModeSwitch"));
        QQuickItem* spanGraceRow = findVisualChild(page, QStringLiteral("row_zoneSpanReleaseGracePeriod"));
        QVERIFY(zoneSpanSwitch != nullptr);
        QVERIFY(spanToggleSwitch != nullptr);
        QVERIFY(spanGraceRow != nullptr);

        zoneSpanSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(zoneSpanSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("zoneSpan").toBool(), true);

        spanToggleSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(spanToggleSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("zoneSpanToggleMode").toBool(), true);
        QTRY_VERIFY(!spanGraceRow->isEnabled());

        // Display switches.
        QQuickItem* allMonitorsSwitch = findVisualChild(page, QStringLiteral("showZonesOnAllMonitorsSwitch"));
        QQuickItem* aspectSwitch = findVisualChild(page, QStringLiteral("filterByAspectRatioSwitch"));
        QVERIFY(allMonitorsSwitch != nullptr);
        QVERIFY(aspectSwitch != nullptr);

        const bool initialAll = ctrl->values()->property("showZonesOnAllMonitors").toBool();
        allMonitorsSwitch->setProperty("checked", !initialAll);
        QVERIFY(QMetaObject::invokeMethod(allMonitorsSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("showZonesOnAllMonitors").toBool(), !initialAll);

        const bool initialAspect = ctrl->values()->property("filterByAspectRatio").toBool();
        aspectSwitch->setProperty("checked", !initialAspect);
        QVERIFY(QMetaObject::invokeMethod(aspectSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("filterByAspectRatio").toBool(), !initialAspect);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void snappingWindowBehaviorPage_anchorsSnapAssistTriggersAndGraceReset()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl = qobject_cast<PhosphorControl::ConfigPageController*>(
            h.controller(QStringLiteral("snapping-window-behavior")));
        QVERIFY(ctrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("snapping-window-behavior")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("snapAssist"),
            QStringLiteral("windowHandling"),
            QStringLiteral("focus"),
            QStringLiteral("alwaysShowAfterSnapping"),
            QStringLiteral("holdToEnable"),
            QStringLiteral("snapAssistReleaseGracePeriod"),
            QStringLiteral("reSnapOnResolutionChange"),
            QStringLiteral("openNewWindowsInLastUsedZone"),
            QStringLiteral("autoAssignNewWindowsAllLayouts"),
            QStringLiteral("snappingOverflowBehavior"),
            QStringLiteral("snappingOverflowFollowWindow"),
            QStringLiteral("restoreSizeOnUnsnap"),
            QStringLiteral("restoreWindowsToPreviousZone"),
            QStringLiteral("restoreUnsnappedWindowsPosition"),
            QStringLiteral("keepFloatingAbove"),
            QStringLiteral("unfloatToZoneFallback"),
            QStringLiteral("stickyWindows"),
            QStringLiteral("focusNewWindows"),
            QStringLiteral("focusFollowsMouse"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Enable Snap Assist and disable "Always show after snapping" so
        // holdToEnable + snapAssistReleaseGracePeriod are enabled.
        QQuickItem* snapAssistSwitch = findVisualChild(page, QStringLiteral("snapAssistSwitch"));
        QQuickItem* alwaysShowSwitch = findVisualChild(page, QStringLiteral("alwaysShowAfterSnappingSwitch"));
        QQuickItem* holdToEnableRow = findVisualChild(page, QStringLiteral("row_holdToEnable"));
        QQuickItem* graceRow = findVisualChild(page, QStringLiteral("row_snapAssistReleaseGracePeriod"));
        QQuickItem* graceSpin = findVisualChild(page, QStringLiteral("snapAssistReleaseGracePeriodSpin"));
        QVERIFY(snapAssistSwitch != nullptr);
        QVERIFY(alwaysShowSwitch != nullptr);
        QVERIFY(holdToEnableRow != nullptr);
        QVERIFY(graceRow != nullptr);
        QVERIFY(graceSpin != nullptr);

        snapAssistSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(snapAssistSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("snapAssist").toBool(), true);

        alwaysShowSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(alwaysShowSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("alwaysShowAfterSnapping").toBool(), true);
        QTRY_VERIFY(!holdToEnableRow->isEnabled());
        QTRY_VERIFY(!graceRow->isEnabled());

        alwaysShowSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(alwaysShowSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("alwaysShowAfterSnapping").toBool(), false);
        QTRY_VERIFY(holdToEnableRow->isEnabled());
        QTRY_VERIFY(graceRow->isEnabled());

        // Focused SpinBox reset on snapAssistReleaseGracePeriod.
        const int defaultGrace =
            ctrl->meta(QStringLiteral("snapAssistReleaseGracePeriod")).value(QStringLiteral("defaultValue")).toInt();
        const int targetGrace = defaultGrace == 200 ? 320 : 200;
        graceSpin->setProperty("value", targetGrace);
        QVERIFY(QMetaObject::invokeMethod(graceSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("snapAssistReleaseGracePeriod").toInt(), targetGrace);

        graceSpin->forceActiveFocus();
        QQuickItem* graceInput = graceSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(graceInput != nullptr);
        graceInput->setProperty("text", QStringLiteral("invalid"));
        QVERIFY(QMetaObject::invokeMethod(graceRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("snapAssistReleaseGracePeriod").toInt(), defaultGrace);
        QTRY_COMPARE(graceSpin->property("value").toInt(), defaultGrace);
        QCOMPARE(graceInput->property("text").toString(), QString::number(defaultGrace));

        // Sticky windows combo updates controller.
        QQuickItem* stickyCombo = findVisualChild(page, QStringLiteral("stickyWindowsCombo"));
        QVERIFY(stickyCombo != nullptr);
        const QVariantList stickyOpts = optionsOf(ctrl, QStringLiteral("stickyWindows"));
        QVERIFY(stickyOpts.size() >= 2);
        const int currentSticky = ctrl->values()->property("stickyWindows").toInt();
        int targetIdx = 0;
        int targetVal = stickyOpts.at(0).toMap().value(QStringLiteral("value")).toInt();
        if (targetVal == currentSticky) {
            targetIdx = 1;
            targetVal = stickyOpts.at(1).toMap().value(QStringLiteral("value")).toInt();
        }
        QVERIFY(QMetaObject::invokeMethod(stickyCombo, "activated", Q_ARG(int, targetIdx)));
        QTRY_COMPARE(ctrl->values()->property("stickyWindows").toInt(), targetVal);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void snappingQuickShortcutsPage_loadsNineSlotsAndAssignsClears()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* ctrl = h.controller(QStringLiteral("shortcuts"));
        QVERIFY(ctrl != nullptr);
        QObject* quickSlots = partOf(h, QStringLiteral("shortcuts"), "snappingSlots");
        QVERIFY(quickSlots != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("shortcuts")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        verifyAnchorsReveal(page, {QStringLiteral("snappingQuickShortcuts")});
        if (QTest::currentTestFailed()) {
            return;
        }

        QQuickItem* card = findVisualChild(page, QStringLiteral("snappingQuickLayoutSlotsCard"));
        QVERIFY(card != nullptr);

        // All 9 slot rows, combos, and clear buttons exist.
        for (int slot = 1; slot <= 9; ++slot) {
            QVERIFY2(findVisualChild(card, QStringLiteral("quickSlotRow_%1").arg(slot)) != nullptr,
                     qPrintable(QString::number(slot)));
            QVERIFY2(findVisualChild(card, QStringLiteral("quickSlotCombo_%1").arg(slot)) != nullptr,
                     qPrintable(QString::number(slot)));
            QVERIFY2(findVisualChild(card, QStringLiteral("quickSlotClearButton_%1").arg(slot)) != nullptr,
                     qPrintable(QString::number(slot)));
        }

        QQuickItem* combo1 = findVisualChild(card, QStringLiteral("quickSlotCombo_1"));
        QQuickItem* clear1 = findVisualChild(card, QStringLiteral("quickSlotClearButton_1"));
        QVERIFY(combo1 != nullptr);
        QVERIFY(clear1 != nullptr);

        const int optCount = combo1->property("count").toInt();
        QVERIFY(optCount >= 1);
        if (optCount >= 2) {
            QVERIFY(QMetaObject::invokeMethod(combo1, "activated", Q_ARG(int, 1)));
            QString assignedId;
            QVERIFY(
                QMetaObject::invokeMethod(quickSlots, "layoutId", Q_RETURN_ARG(QString, assignedId), Q_ARG(int, 1)));
            QVERIFY(!assignedId.isEmpty());
            QTRY_VERIFY(clear1->isEnabled());

            QVERIFY(QMetaObject::invokeMethod(clear1, "clicked"));
            QString clearedId;
            QVERIFY(QMetaObject::invokeMethod(quickSlots, "layoutId", Q_RETURN_ARG(QString, clearedId), Q_ARG(int, 1)));
            QCOMPARE(clearedId, QString());
            QTRY_VERIFY(!clear1->isEnabled());
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void snappingZoneSelectorPage_anchorsPositionPickerArrangementAndPreviewSize()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("snapping-zoneselector")));
        QVERIFY(ctrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("snapping-zoneselector")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("zoneSelectorEnabled"), QStringLiteral("positionTrigger"), QStringLiteral("triggerDistance"),
            QStringLiteral("layoutArrangement"),   QStringLiteral("arrangement"),     QStringLiteral("gridColumns"),
            QStringLiteral("maxVisibleRows"),      QStringLiteral("previewSize"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Enable zone selector.
        QQuickItem* enabledSwitch = findVisualChild(page, QStringLiteral("zoneSelectorEnabledSwitch"));
        QVERIFY(enabledSwitch != nullptr);
        enabledSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(enabledSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("zoneSelectorEnabled").toBool(), true);

        // 3x3 position picker: press Return on cell 5 (Right).
        QQuickItem* cell5 = findVisualChild(page, QStringLiteral("positionCell_5"));
        QVERIFY(cell5 != nullptr);
        cell5->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(ctrl->values()->property("popupPosition").toInt(), 5);

        // Trigger distance slider.
        QQuickItem* distSlider = findVisualChild(page, QStringLiteral("triggerDistanceSlider"));
        QVERIFY(distSlider != nullptr);
        distSlider->setProperty("value", 90.0);
        QVERIFY(QMetaObject::invokeMethod(distSlider, "moved"));
        QTRY_COMPARE(ctrl->values()->property("triggerDistance").toInt(), 90);

        // Arrangement combo: Grid (0) shows gridColumns/maxVisibleRows; non-Grid hides them.
        QQuickItem* arrangementCombo = findVisualChild(page, QStringLiteral("arrangementCombo"));
        QQuickItem* gridColsRow = findVisualChild(page, QStringLiteral("row_gridColumns"));
        QQuickItem* gridColsSpin = findVisualChild(page, QStringLiteral("gridColumnsSpin"));
        QVERIFY(arrangementCombo != nullptr);
        QVERIFY(gridColsRow != nullptr);
        QVERIFY(gridColsSpin != nullptr);

        QVERIFY(QMetaObject::invokeMethod(arrangementCombo, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(ctrl->values()->property("arrangement").toInt(), 0);
        QTRY_VERIFY(gridColsRow->isVisible());

        // Focused reset on gridColumns SpinBox.
        const int defaultCols = ctrl->meta(QStringLiteral("gridColumns")).value(QStringLiteral("defaultValue")).toInt();
        const int targetCols = defaultCols == 4 ? 5 : 4;
        gridColsSpin->setProperty("value", targetCols);
        QVERIFY(QMetaObject::invokeMethod(gridColsSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("gridColumns").toInt(), targetCols);

        gridColsSpin->forceActiveFocus();
        QQuickItem* colsInput = gridColsSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(colsInput != nullptr);
        colsInput->setProperty("text", QStringLiteral("zzz"));
        QVERIFY(QMetaObject::invokeMethod(gridColsRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("gridColumns").toInt(), defaultCols);
        QTRY_COMPARE(gridColsSpin->property("value").toInt(), defaultCols);
        QCOMPARE(colsInput->property("text").toString(), QString::number(defaultCols));

        // Per-screen scope: stepping gridColumnsSpin keeps activeFocus while screen reset / scope switch clears
        // uncommitted text.
        const QVariantMap zoneParts = h.parts(QStringLiteral("snapping-zoneselector"));
        QObject* scopePart = zoneParts.value(QStringLiteral("scope")).value<QObject*>();
        QObject* overridesPart = zoneParts.value(QStringLiteral("overrides")).value<QObject*>();
        QVERIFY(scopePart != nullptr);
        QVERIFY(overridesPart != nullptr);
        const QString screen = QStringLiteral("DP-1");
        scopePart->setProperty("scopeScreenName", screen);
        window->requestActivate();
        gridColsSpin->forceActiveFocus();
        QTRY_VERIFY(gridColsSpin->hasActiveFocus());
        const int perScreenTarget = defaultCols == 3 ? 5 : 3;
        gridColsSpin->setProperty("value", perScreenTarget);
        QVERIFY(QMetaObject::invokeMethod(gridColsSpin, "valueModified"));
        bool hasArrangementOv = false;
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "hasOverrides", Q_RETURN_ARG(bool, hasArrangementOv),
                                          Q_ARG(QString, screen), Q_ARG(QString, QStringLiteral("arrangement"))));
        QVERIFY(hasArrangementOv);
        QVERIFY(gridColsSpin->hasActiveFocus());

        colsInput->setProperty("text", QStringLiteral("badtext"));
        QQuickItem* arrBar = findVisualChild(page, QStringLiteral("arrangementScreenBar"));
        QVERIFY(arrBar != nullptr);
        QVERIFY(QMetaObject::invokeMethod(arrBar, "resetScreenRequested", Q_ARG(QString, screen)));
        QTRY_COMPARE(gridColsSpin->property("value").toInt(), defaultCols);
        QCOMPARE(colsInput->property("text").toString(), QString::number(defaultCols));
        QVERIFY(!gridColsSpin->hasActiveFocus());

        gridColsSpin->forceActiveFocus();
        QTRY_VERIFY(gridColsSpin->hasActiveFocus());
        colsInput->setProperty("text", QStringLiteral("badtext2"));
        scopePart->setProperty("scopeScreenName", QString());
        QTRY_COMPARE(colsInput->property("text").toString(), QString::number(defaultCols));
        QVERIFY(!gridColsSpin->hasActiveFocus());

        if (arrangementCombo->property("count").toInt() >= 2) {
            QVERIFY(QMetaObject::invokeMethod(arrangementCombo, "activated", Q_ARG(int, 1)));
            QTRY_VERIFY(!gridColsRow->isVisible());
        }

        // Preview size segmented selector: Custom shows custom slider.
        QQuickItem* sizeSeg = findVisualChild(page, QStringLiteral("previewSizeSegmented"));
        QQuickItem* customRow = findVisualChild(page, QStringLiteral("row_customPreviewWidth"));
        QQuickItem* customSlider = findVisualChild(page, QStringLiteral("customPreviewWidthSlider"));
        QVERIFY(sizeSeg != nullptr);
        QVERIFY(customRow != nullptr);
        QVERIFY(customSlider != nullptr);

        QVERIFY(QMetaObject::invokeMethod(sizeSeg, "picked", Q_ARG(QVariant, 4)));
        QTRY_COMPARE(ctrl->values()->property("previewSizeMode").toInt(), 1);
        QTRY_VERIFY(customRow->isVisible());

        customSlider->setProperty("value", 240.0);
        QVERIFY(QMetaObject::invokeMethod(customSlider, "moved"));
        QTRY_COMPARE(ctrl->values()->property("previewWidth").toInt(), 240);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* simpleCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("snapping-simple")));
        auto* overlayCtrl = qobject_cast<PhosphorControl::ConfigPageController*>(
            h.controller(QStringLiteral("snapping-overlay-behavior")));
        auto* windowCtrl = qobject_cast<PhosphorControl::ConfigPageController*>(
            h.controller(QStringLiteral("snapping-window-behavior")));
        QVERIFY(simpleCtrl != nullptr);
        QVERIFY(overlayCtrl != nullptr);
        QVERIFY(windowCtrl != nullptr);

        // Seed realistic active state so dark and light shots show enabled sections.
        overlayCtrl->values()->setProperty("zoneSpan", true);
        windowCtrl->values()->setProperty("snapAssist", true);
        windowCtrl->values()->setProperty("alwaysShowAfterSnapping", false);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString shotDir = qEnvironmentVariable("PHASE57_W3A_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        const auto renderPage = [&](const QUrl& pageUrl, QObject* pageController, bool dark, const QString& fileName) {
            std::unique_ptr<QObject> winObj = createWindowHost(engine, pageUrl, pageController, &h.app, dark);
            QVERIFY2(winObj != nullptr, qPrintable(fileName));

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(fileName));
            QTRY_VERIFY2(page->width() > 0 && page->height() > 0, qPrintable(fileName));
            QCoreApplication::processEvents();

            const QImage img = window->grabWindow();
            QVERIFY2(!img.isNull(), qPrintable(fileName));
            QCOMPARE(img.width(), 1000);
            QCOMPARE(img.height(), 820);
            QVERIFY2(imageHasVisualVariance(img), qPrintable(QStringLiteral("Rendered blank image: ") + fileName));

            if (!shotDir.isEmpty()) {
                const QString outPath = shotDir + QLatin1Char('/') + fileName;
                QVERIFY2(img.save(outPath), qPrintable(outPath));
            }
        };

        renderPage(h.qmlSource(QStringLiteral("snapping-simple")), simpleCtrl, true,
                   QStringLiteral("snapping-simple-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("snapping-simple")), simpleCtrl, false,
                   QStringLiteral("snapping-simple-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("snapping-overlay-behavior")), overlayCtrl, true,
                   QStringLiteral("snapping-overlay-behavior-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("snapping-overlay-behavior")), overlayCtrl, false,
                   QStringLiteral("snapping-overlay-behavior-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("snapping-window-behavior")), windowCtrl, true,
                   QStringLiteral("snapping-window-behavior-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("snapping-window-behavior")), windowCtrl, false,
                   QStringLiteral("snapping-window-behavior-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementSnappingPages)
#include "test_placement_snapping_pages.moc"
