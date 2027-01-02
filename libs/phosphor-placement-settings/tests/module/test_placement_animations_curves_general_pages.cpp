// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3f-1 ported animation curve and general
// pages of `placement.so` (Phosphor.Design + Phosphor.Settings +
// Phosphor.Style, zero Kirigami, zero QtQuick.Controls, zero
// Phosphor.Components, zero PhosphorMotionAnimation):
//   * Static source purity across the Wave 3f-1 files under
//     qml/pages/animations/ plus qml/components/GlobalTimingDefaultsCard.qml
//   * AnimationsGeneralPage & AnimationWindowFilterCard: all 8 manifest search
//     anchors, global defaults toggle, sequencing/stagger controls, filter
//     switches and focused SpinBox resets
//   * AnimationsSimplePage: header GlobalTimingDefaultsCard +
//     AnimationWindowFilterCard integration and anchor registration
//   * AnimationProfileEditor & CurveEditorDialog: modal open, easing preset
//     and custom bezier/spring edits, inline Save-as-preset flow, single-submit
//     guard, focus restore, shader picker and revert links
//   * Offscreen software rendering of dark + light screenshots for
//     AnimationsGeneralPage and AnimationsSimplePage (exported via
//     PHASE57_W3F1_SHOT_DIR)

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
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/AnimationsPagesHostWindow.qml")));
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

class TestPlacementAnimationsCurvesGeneralPages : public QObject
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
        for (const QString& anchor : anchors) {
            QTRY_VERIFY2(scroller->property("_searchAnchors").toMap().contains(anchor),
                         qPrintable(QStringLiteral("Missing search anchor: ") + anchor));
            QVERIFY2(QMetaObject::invokeMethod(page, "revealAnchor", Q_ARG(QString, anchor)), qPrintable(anchor));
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

    void qmlSources_portedAnimationFilesArePure()
    {
        const QStringList portedFiles{
            QStringLiteral("qml/pages/animations/CurveThumbnail.qml"),
            QStringLiteral("qml/pages/animations/CurveEditorDialog.qml"),
            QStringLiteral("qml/pages/animations/AnimationWindowFilterCard.qml"),
            QStringLiteral("qml/pages/animations/AnimationsGeneralPage.qml"),
            QStringLiteral("qml/pages/animations/AnimationsSimplePage.qml"),
            QStringLiteral("qml/pages/animations/AnimationProfileEditor.qml"),
            QStringLiteral("qml/components/GlobalTimingDefaultsCard.qml"),
        };

        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : portedFiles) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Phosphor.Components")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
            const QString stripped = PlacementTest::stripComments(src);
            const auto match = unannotatedTypedFnRe.match(stripped);
            QVERIFY2(!match.hasMatch(), qPrintable(rel + QStringLiteral(": ") + match.captured(0)));
        }
    }

    void animationsGeneralPage_anchorsControlsSpinBoxResetAndFilterCard()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("animations-general")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("animations-general")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("globalAnimationDefaults"),
            QStringLiteral("multipleWindows"),
            QStringLiteral("staggerDelay"),
            QStringLiteral("windowFiltering"),
            QStringLiteral("excludeTransient"),
            QStringLiteral("excludeNotificationsAndOsds"),
            QStringLiteral("minimumWindowWidth"),
            QStringLiteral("minimumWindowHeight"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }
        // Minimum distance is file-only (no UI row).
        QCOMPARE(findVisualChild(page, QStringLiteral("row_minimumDistance")), nullptr);

        // Global animations enable toggle writes through controller.values.
        QQuickItem* enableSwitch = nullptr;
        QTRY_VERIFY((enableSwitch = findVisualChild(page, QStringLiteral("globalAnimationDefaultsSwitch"))) != nullptr);
        const bool initialEnabled = ctrl->values()->property("globalAnimationDefaults").toBool();
        enableSwitch->setProperty("checked", !initialEnabled);
        QVERIFY(QMetaObject::invokeMethod(enableSwitch, "toggled"));
        QCOMPARE(ctrl->values()->property("globalAnimationDefaults").toBool(), !initialEnabled);
        // Restore enabled so child controls stay enabled.
        enableSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(enableSwitch, "toggled"));
        QCOMPARE(ctrl->values()->property("globalAnimationDefaults").toBool(), true);

        // Multiple windows combo reveals Stagger delay row on cascade mode (index 1).
        QQuickItem* sequenceCombo = nullptr;
        QQuickItem* staggerRow = nullptr;
        QTRY_VERIFY((sequenceCombo = findVisualChild(page, QStringLiteral("sequenceModeCombo"))) != nullptr);
        QTRY_VERIFY((staggerRow = findVisualChild(page, QStringLiteral("row_staggerDelay"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(sequenceCombo, "activated", Q_ARG(int, 1)));
        QTRY_VERIFY(staggerRow->isVisible());

        QQuickItem* staggerSlider = nullptr;
        QTRY_VERIFY((staggerSlider = findVisualChild(page, QStringLiteral("staggerDelaySlider"))) != nullptr);
        staggerSlider->setProperty("value", 60);
        QVERIFY(QMetaObject::invokeMethod(staggerSlider, "moved"));

        // Window filtering toggles and focused SpinBox reset (two-step editor sync).
        QQuickItem* transientSwitch = nullptr;
        QQuickItem* osdSwitch = nullptr;
        QQuickItem* minWidthRow = nullptr;
        QQuickItem* minWidthSpin = nullptr;
        QTRY_VERIFY((transientSwitch = findVisualChild(page, QStringLiteral("excludeTransientSwitch"))) != nullptr);
        QTRY_VERIFY((osdSwitch = findVisualChild(page, QStringLiteral("excludeNotificationsAndOsdsSwitch")))
                    != nullptr);
        QTRY_VERIFY((minWidthRow = findVisualChild(page, QStringLiteral("row_minimumWindowWidth"))) != nullptr);
        QTRY_VERIFY((minWidthSpin = findVisualChild(page, QStringLiteral("minimumWindowWidthSpin"))) != nullptr);

        const bool initialTransient = ctrl->values()->property("excludeTransient").toBool();
        transientSwitch->setProperty("checked", !initialTransient);
        QVERIFY(QMetaObject::invokeMethod(transientSwitch, "toggled"));
        QCOMPARE(ctrl->values()->property("excludeTransient").toBool(), !initialTransient);

        const bool initialOsd = ctrl->values()->property("excludeNotificationsAndOsds").toBool();
        osdSwitch->setProperty("checked", !initialOsd);
        QVERIFY(QMetaObject::invokeMethod(osdSwitch, "toggled"));
        QCOMPARE(ctrl->values()->property("excludeNotificationsAndOsds").toBool(), !initialOsd);

        // Modify minWidth, focus the SpinBox with dirty editor text, then trigger row reset.
        minWidthSpin->setProperty("value", 240);
        QVERIFY(QMetaObject::invokeMethod(minWidthSpin, "valueModified"));
        QCOMPARE(ctrl->values()->property("minimumWindowWidth").toInt(), 240);
        QTRY_COMPARE(minWidthRow->property("modified").toBool(), true);

        minWidthSpin->forceActiveFocus();
        QTRY_VERIFY(minWidthSpin->hasActiveFocus());
        auto* spinEditor = qobject_cast<QQuickItem*>(minWidthSpin->property("contentItem").value<QObject*>());
        QVERIFY(spinEditor != nullptr);
        spinEditor->setProperty("text", QStringLiteral("999"));

        QVERIFY(QMetaObject::invokeMethod(minWidthRow, "reset"));
        const int defaultMinWidth =
            ctrl->meta(QStringLiteral("minimumWindowWidth")).value(QStringLiteral("defaultValue")).toInt();
        QTRY_COMPARE(ctrl->values()->property("minimumWindowWidth").toInt(), defaultMinWidth);
        QTRY_COMPARE(minWidthSpin->property("value").toInt(), defaultMinWidth);
        QTRY_COMPARE(spinEditor->property("text").toString(), minWidthSpin->property("displayText").toString());

        // External controller reset while minWidthSpin holds activeFocus clears focus and syncs editor cleanly.
        minWidthSpin->forceActiveFocus();
        QTRY_VERIFY(minWidthSpin->hasActiveFocus());
        minWidthSpin->setProperty("value", 240);
        QVERIFY(QMetaObject::invokeMethod(minWidthSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("minimumWindowWidth").toInt(), 240);
        spinEditor->setProperty("text", QStringLiteral("stale"));
        ctrl->resetAnchors({QStringLiteral("minimumWindowWidth")});
        QTRY_VERIFY(!minWidthSpin->hasActiveFocus());
        QTRY_COMPARE(minWidthSpin->property("value").toInt(), defaultMinWidth);
        QTRY_COMPARE(spinEditor->property("text").toString(), minWidthSpin->property("displayText").toString());

        // The file has a text that is no curve. The editor shows a default, and Apply writes it.
        QQuickItem* const defaults = findVisualChild(page, QStringLiteral("sectionGlobalAnimationDefaults"));
        QQuickItem* const editor = findVisualChild(page, QStringLiteral("globalAnimationProfileEditor"));
        QVERIFY(defaults != nullptr && editor != nullptr);
        QVERIFY(!editor->property("curveUnset").toBool());
        auto* settings = defaults->property("cardSettings").value<QObject*>();
        QVERIFY(settings != nullptr);
        QVERIFY(settings->setProperty("animationEasingCurve", QStringLiteral("spring:none")));
        QTRY_VERIFY(editor->property("curveUnset").toBool());
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(editor, QStringLiteral("customizeCurveButton")), "clicked"));
        QObject* const dialog = editor->findChild<QObject*>(QStringLiteral("curveDialog"));
        QVERIFY(dialog != nullptr);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog->property("contentItem").value<QQuickItem*>(), "accepted"));
        QTRY_COMPARE(settings->property("animationEasingCurve").toString(), QStringLiteral("spring:12.00,0.80"));
        QTRY_VERIFY(!editor->property("curveUnset").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void animationsSimplePage_loadsHeaderCardsAndAnchors()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("animations-simple")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("animations-simple")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        QQuickItem* globalDefaults = nullptr;
        QQuickItem* filterCard = nullptr;
        QTRY_VERIFY((globalDefaults = findVisualChild(page, QStringLiteral("sectionGlobalAnimationDefaults")))
                    != nullptr);
        QTRY_VERIFY((filterCard = findVisualChild(page, QStringLiteral("animationWindowFilterCard"))) != nullptr);
        QVERIFY(globalDefaults->height() > 0);
        QVERIFY(filterCard->height() > 0);

        // All 6 simple-page header anchors register cleanly.
        const QVariantMap registeredAnchors = page->property("_searchAnchors").toMap();
        for (const QString& anchor : {QStringLiteral("globalAnimationDefaults"), QStringLiteral("windowFiltering"),
                                      QStringLiteral("excludeTransient"), QStringLiteral("excludeNotificationsAndOsds"),
                                      QStringLiteral("minimumWindowWidth"), QStringLiteral("minimumWindowHeight")}) {
            QVERIFY2(registeredAnchors.contains(anchor),
                     qPrintable(QStringLiteral("Missing simple anchor: ") + anchor));
        }

        // Toggle filter switch inside simple page header.
        QQuickItem* transientSwitch = nullptr;
        QTRY_VERIFY((transientSwitch = findVisualChild(filterCard, QStringLiteral("excludeTransientSwitch")))
                    != nullptr);
        const bool before = ctrl->values()->property("excludeTransient").toBool();
        transientSwitch->setProperty("checked", !before);
        QVERIFY(QMetaObject::invokeMethod(transientSwitch, "toggled"));
        QCOMPARE(ctrl->values()->property("excludeTransient").toBool(), !before);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void profileEditorAndCurveEditorDialog_modalPresetsBezierSpringSingleSubmitAndFocusRestore()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* shadersPart = partOf(h, QStringLiteral("animations-general"), "shaders");
        QVERIFY(shadersPart != nullptr);

        const auto cleanupPresets = qScopeGuard([shadersPart]() {
            QMetaObject::invokeMethod(shadersPart, "removeUserPreset",
                                      Q_ARG(QString, QStringLiteral("Dialog Saved Curve")));
        });

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QQmlComponent hostComp(&engine);
        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var animationsObj
                property alias editor: profileEditor
                property int curveEdits: 0
                property int durationEdits: 0
                property int curveReverts: 0
                property int durationReverts: 0
                property string lastShaderActivated: ""

                width: 900
                height: 640
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                AnimationProfileEditor {
                    id: profileEditor
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    animations: win.animationsObj
                    eventLabel: "Window opened"
                    shaderLegSupported: true
                    showTimingSection: true
                    showOverrideStatus: true
                    curveOverridden: true
                    durationOverridden: true
                    shaderPresetBridge: null
                    shaderSupportsPresets: false
                    shaderOwnParams: ({})
                    availableShaders: [
                        { "id": "pack.fade", "name": "Fade", "category": "Appearance", "description": "Smooth fade" }
                    ]
                    onCurveEdited: win.curveEdits = win.curveEdits + 1
                    onDurationEdited: win.durationEdits = win.durationEdits + 1
                    onCurveRevertRequested: win.curveReverts = win.curveReverts + 1
                    onDurationRevertRequested: win.durationReverts = win.durationReverts + 1
                    onShaderEffectActivated: id => {
                        win.lastShaderActivated = id;
                        profileEditor.shaderEffectId = id;
                    }
                }
            }
        )");
        hostComp.setData(qml, QUrl(QStringLiteral("qrc:/test/ProfileEditorHost.qml")));
        QVERIFY2(hostComp.isReady(), qPrintable(hostComp.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("animationsObj"), QVariant::fromValue(shadersPart));
        std::unique_ptr<QObject> winObj(hostComp.createWithInitialProperties(initProps));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* editor = winObj->property("editor").value<QQuickItem*>();
        QVERIFY(editor != nullptr);

        // Revert links emit signals cleanly.
        QQuickItem* curveRevert = nullptr;
        QQuickItem* durationRevert = nullptr;
        QTRY_VERIFY((curveRevert = findVisualChild(editor, QStringLiteral("curveRevertLink"))) != nullptr);
        QTRY_VERIFY((durationRevert = findVisualChild(editor, QStringLiteral("durationRevertLink"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(curveRevert, "clicked"));
        QVERIFY(QMetaObject::invokeMethod(durationRevert, "clicked"));
        QCOMPARE(winObj->property("curveReverts").toInt(), 1);
        QCOMPARE(winObj->property("durationReverts").toInt(), 1);

        // Shader picker selects pack.fade and expands the section.
        QQuickItem* shaderCombo = nullptr;
        QTRY_VERIFY((shaderCombo = findVisualChild(editor, QStringLiteral("shaderPickerCombo"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(shaderCombo, "activated", Q_ARG(int, 1)));
        QCOMPARE(winObj->property("lastShaderActivated").toString(), QStringLiteral("pack.fade"));
        QCOMPARE(editor->property("shaderSectionExpanded").toBool(), true);

        // Focus Customize… button and open CurveEditorDialog (easing mode).
        QQuickItem* customizeBtn = nullptr;
        QTRY_VERIFY((customizeBtn = findVisualChild(editor, QStringLiteral("customizeCurveButton"))) != nullptr);
        customizeBtn->forceActiveFocus();
        QTRY_VERIFY(customizeBtn->hasActiveFocus());

        QVERIFY(QMetaObject::invokeMethod(customizeBtn, "clicked"));

        QObject* curveDialog = editor->findChild<QObject*>(QStringLiteral("curveDialog"));
        QVERIFY(curveDialog != nullptr);
        QTRY_COMPARE(curveDialog->property("opened").toBool(), true);
        // Verify popup stays strictly clamped inside window - 2 * margins.
        const qreal dialogW = curveDialog->property("width").toReal();
        const qreal dialogH = curveDialog->property("height").toReal();
        QVERIFY(dialogW > 0 && dialogW <= 900.0 - 16.0);
        QVERIFY(dialogH > 0 && dialogH <= 640.0 - 16.0);

        auto* dialogCard = qobject_cast<QQuickItem*>(curveDialog->property("contentItem").value<QObject*>());
        QVERIFY(dialogCard != nullptr);

        // An elastic curve has sliders for its overshoot and its period.
        const auto part = [dialogCard](const char* name) {
            return findVisualChild(dialogCard, QString::fromLatin1(name));
        };
        QTRY_VERIFY(part("easingPresets") != nullptr);
        QQuickItem* const graph = part("curveGraph");
        QVERIFY(graph != nullptr);
        QVERIFY(QMetaObject::invokeMethod(part("easingPresets"), "picked", Q_ARG(int, 6)));
        QTRY_VERIFY(part("curveOvershoot") != nullptr && part("curveOvershoot")->isVisible());
        QTRY_VERIFY(part("curvePeriod") != nullptr && part("curvePeriod")->isVisible());

        // A drag of the two handles.
        graph->setProperty("x1", 0.25);
        graph->setProperty("y1", 0.9);
        graph->setProperty("x2", 0.45);
        graph->setProperty("y2", 1.0);
        QVERIFY(QMetaObject::invokeMethod(graph, "edited"));
        QTRY_VERIFY(!part("curvePeriod")->isVisible());
        QVERIFY(!part("userPresetGroup")->isVisible());

        // Save current curve as user preset inline without closing the dialog.
        QQuickItem* saveAsBtn = nullptr;
        QTRY_VERIFY((saveAsBtn = findVisualChild(dialogCard, QStringLiteral("saveAsPresetButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(saveAsBtn, "clicked"));
        QQuickItem* saveField = nullptr;
        QTRY_VERIFY((saveField = findVisualChild(dialogCard, QStringLiteral("presetNameField"))) != nullptr);
        QTRY_VERIFY(saveField->isVisible());
        QTRY_VERIFY(saveField->hasActiveFocus());
        // Rejected preset name keeps the field visible with its text intact.
        saveField->setProperty("text", QStringLiteral("window.appearance.open"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(saveField->isVisible());
        QCOMPARE(saveField->property("text").toString(), QStringLiteral("window.appearance.open"));

        saveField->setProperty("text", QStringLiteral("Dialog Saved Curve"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!saveField->isVisible());
        QCOMPARE(curveDialog->property("opened").toBool(), true);

        QVariantList savedPresets;
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "userPresets", Q_RETURN_ARG(QVariantList, savedPresets)));
        QCOMPARE(savedPresets.size(), 1);
        // The saved curve is at once in the group "Mine", and it has the mark.
        QTRY_VERIFY(part("userPresetGroup")->isVisible());
        QCOMPARE(part("userPresets")->property("model").toList().size(), 1);
        QCOMPARE(part("userPresets")->property("current").toInt(), 0);

        // Escape in the field closes only the field, and the dialog keeps the focus.
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        saveAsBtn->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(saveField->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        QCOMPARE(curveDialog->property("opened").toBool(), true);

        // Another curve, and then the saved one again.
        QVERIFY(QMetaObject::invokeMethod(part("easingPresets"), "picked", Q_ARG(int, 0)));
        QTRY_COMPARE(part("userPresets")->property("current").toInt(), -1);
        QVERIFY(QMetaObject::invokeMethod(part("userPresets"), "picked", Q_ARG(int, 0)));
        QTRY_COMPARE(part("userPresets")->property("current").toInt(), 0);

        // LIBRARY_SHOT_DIR gets a picture of the dialog with the curves of the user.
        const QString shots = qEnvironmentVariable("LIBRARY_SHOT_DIR");
        QImage before;
        for (const char* scheme : {"light", "dark"}) {
            QQmlExpression setScheme(qmlContext(editor), editor,
                                     QStringLiteral("Theme.scheme = \"%1\"").arg(QLatin1String(scheme)));
            setScheme.evaluate();
            QVERIFY2(!setScheme.hasError(), qPrintable(setScheme.error().toString()));
            QTest::qWait(200);
            const QImage image = window->grabWindow();
            QVERIFY(imageHasVisualVariance(image));
            QVERIFY(image != before);
            before = image;
            if (!shots.isEmpty()) {
                QVERIFY(QDir().mkpath(shots));
                QVERIFY(image.save(QStringLiteral("%1/curve-dialog-%2.png").arg(shots, QLatin1String(scheme))));
            }
        }

        // Apply easing curve -> updates editor, closes modal, restores focus to customizeBtn.
        const int curveEditsBefore = winObj->property("curveEdits").toInt();
        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QTRY_COMPARE(curveDialog->property("opened").toBool(), false);
        QCOMPARE(editor->property("easingCurve").toString(), QStringLiteral("0.25,0.90,0.45,1.00"));
        QCOMPARE(winObj->property("curveEdits").toInt(), curveEditsBefore + 1);
        QTRY_VERIFY(customizeBtn->hasActiveFocus());

        // Single-submit guard: stray accepted() while closed does not re-emit curveEdited.
        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QCOMPARE(winObj->property("curveEdits").toInt(), curveEditsBefore + 1);

        // Switch to Spring mode, open CurveEditorDialog, edit spring preset + sliders, apply.
        QQuickItem* timingModeCombo = nullptr;
        QTRY_VERIFY((timingModeCombo = findVisualChild(editor, QStringLiteral("timingModeCombo"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(timingModeCombo, "activated", Q_ARG(int, 1)));
        QCOMPARE(editor->property("timingMode").toInt(), 1);

        QVERIFY(QMetaObject::invokeMethod(customizeBtn, "clicked"));
        QTRY_COMPARE(curveDialog->property("opened").toBool(), true);

        QTRY_VERIFY(part("springPresets") != nullptr && part("springPresets")->isVisible());
        // The saved curve is an easing curve, so the springs have no group "Mine".
        QVERIFY(!part("userPresetGroup")->isVisible());
        QVERIFY(QMetaObject::invokeMethod(part("springPresets"), "picked", Q_ARG(int, 2)));
        for (const auto& [name, number] : {std::pair("curveSpeed", 16.0), std::pair("curveDamping", 0.65)}) {
            QQuickItem* const slider = part(name);
            QVERIFY2(slider != nullptr && slider->isVisible(), name);
            slider->setProperty("value", number);
            QVERIFY(QMetaObject::invokeMethod(slider, "moved"));
        }

        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QTRY_COMPARE(curveDialog->property("opened").toBool(), false);
        QVERIFY(qAbs(editor->property("springOmega").toReal() - 16.0) < 0.01);
        QVERIFY(qAbs(editor->property("springZeta").toReal() - 0.65) < 0.01);
        QTRY_VERIFY(customizeBtn->hasActiveFocus());

        // Apply with no change makes an inherited curve the curve of the event. An own curve stays.
        for (const bool own : {true, false}) {
            editor->setProperty("curveOverridden", own);
            const int edits = winObj->property("curveEdits").toInt();
            QVERIFY(QMetaObject::invokeMethod(customizeBtn, "clicked"));
            QTRY_COMPARE(curveDialog->property("opened").toBool(), true);
            QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
            QTRY_COMPARE(curveDialog->property("opened").toBool(), false);
            QCOMPARE(winObj->property("curveEdits").toInt(), edits + (own ? 0 : 1));
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* generalCtrl = h.controller(QStringLiteral("animations-general"));
        auto* simpleCtrl = h.controller(QStringLiteral("animations-simple"));
        QVERIFY(generalCtrl != nullptr);
        QVERIFY(simpleCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString shotDir = qEnvironmentVariable("PHASE57_W3F1_SHOT_DIR");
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

        renderPage(h.qmlSource(QStringLiteral("animations-general")), generalCtrl, true,
                   QStringLiteral("animations-general-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("animations-general")), generalCtrl, false,
                   QStringLiteral("animations-general-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("animations-simple")), simpleCtrl, true,
                   QStringLiteral("animations-simple-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("animations-simple")), simpleCtrl, false,
                   QStringLiteral("animations-simple-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementAnimationsCurvesGeneralPages)
#include "test_placement_animations_curves_general_pages.moc"
