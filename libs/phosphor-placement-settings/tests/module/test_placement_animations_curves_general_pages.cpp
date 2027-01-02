// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3f-1 ported animation curve and general
// pages of `placement.so` (Phosphor.Design + Phosphor.Settings +
// Phosphor.Style, zero Kirigami, zero QtQuick.Controls, zero
// Phosphor.Components, zero PhosphorMotionAnimation):
//   * Static source purity across all 10 Wave 3f-1 files under
//     qml/pages/animations/ plus qml/components/GlobalTimingDefaultsCard.qml
//   * AnimationsGeneralPage & AnimationWindowFilterCard: all 8 manifest search
//     anchors, global defaults toggle, sequencing/stagger controls, filter
//     switches and focused SpinBox resets
//   * AnimationsSimplePage: header GlobalTimingDefaultsCard +
//     AnimationWindowFilterCard integration and anchor registration
//   * AnimationsPresetsPage: both manifest search anchors, built-in and user
//     preset apply, delete confirmation modal (safe default, cancel/accept,
//     single-submit guard, focus restore)
//   * AnimationProfileEditor & CurveEditorDialog: modal open, easing preset
//     and custom bezier/spring edits, inline Save-as-preset flow, single-submit
//     guard, focus restore, shader picker and revert links
//   * Offscreen software rendering of dark + light screenshots for
//     AnimationsGeneralPage, AnimationsSimplePage, and AnimationsPresetsPage
//     (exported via PHASE57_W3F1_SHOT_DIR)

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
            QStringLiteral("qml/pages/animations/AnimatedBoxTrack.qml"),
            QStringLiteral("qml/pages/animations/CurveThumbnail.qml"),
            QStringLiteral("qml/pages/animations/EasingPreview.qml"),
            QStringLiteral("qml/pages/animations/SpringPreview.qml"),
            QStringLiteral("qml/pages/animations/CurveEditorDialog.qml"),
            QStringLiteral("qml/pages/animations/AnimationWindowFilterCard.qml"),
            QStringLiteral("qml/pages/animations/AnimationsGeneralPage.qml"),
            QStringLiteral("qml/pages/animations/AnimationsSimplePage.qml"),
            QStringLiteral("qml/pages/animations/AnimationsPresetsPage.qml"),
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

    void animationsPresetsPage_anchorsApplyBuiltInAndUserPresetCrud()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl = h.controller(QStringLiteral("animations-presets"));
        QVERIFY(ctrl != nullptr);
        QObject* shadersPart = partOf(h, QStringLiteral("animations-presets"), "shaders");
        QVERIFY(shadersPart != nullptr);

        const auto cleanupPresets = qScopeGuard([shadersPart]() {
            QMetaObject::invokeMethod(shadersPart, "removeUserPreset", Q_ARG(QString, QStringLiteral("My Easing")));
            QMetaObject::invokeMethod(shadersPart, "removeUserPreset", Q_ARG(QString, QStringLiteral("My Spring")));
        });

        bool addedEasing = false;
        QVariantMap easingPayload;
        easingPayload.insert(QStringLiteral("curve"), QStringLiteral("0.20,0.80,0.40,1.00"));
        easingPayload.insert(QStringLiteral("duration"), 240);
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "addUserPreset", Q_RETURN_ARG(bool, addedEasing),
                                          Q_ARG(QString, QStringLiteral("My Easing")),
                                          Q_ARG(QVariantMap, easingPayload)));
        QVERIFY(addedEasing);

        bool addedSpring = false;
        QVariantMap springPayload;
        springPayload.insert(QStringLiteral("curve"), QStringLiteral("spring:15.00,0.75"));
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "addUserPreset", Q_RETURN_ARG(bool, addedSpring),
                                          Q_ARG(QString, QStringLiteral("My Spring")),
                                          Q_ARG(QVariantMap, springPayload)));
        QVERIFY(addedSpring);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("animations-presets")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        verifyAnchorsReveal(page, {QStringLiteral("easingPresets"), QStringLiteral("springPresets")});
        if (QTest::currentTestFailed()) {
            return;
        }

        // Built-in and user preset rows exist.
        QQuickItem* builtInApply = nullptr;
        QQuickItem* userEasingApply = nullptr;
        QQuickItem* deleteEasingBtn = nullptr;
        QQuickItem* userSpringRow = nullptr;
        QTRY_VERIFY((builtInApply = findVisualChild(page, QStringLiteral("useEasingPreset_0"))) != nullptr);
        QTRY_VERIFY((userEasingApply = findVisualChild(page, QStringLiteral("useUserEasingPreset_0"))) != nullptr);
        QTRY_VERIFY((deleteEasingBtn = findVisualChild(page, QStringLiteral("deleteUserEasingPreset_0"))) != nullptr);
        QTRY_VERIFY((userSpringRow = findVisualChild(page, QStringLiteral("userSpringPresetRow_0"))) != nullptr);
        QVERIFY(userSpringRow->isVisible());
        for (const char* name : {"deleteUserEasingPreset_0", "deleteUserSpringPreset_0"}) {
            QQuickItem* button = nullptr;
            QTRY_VERIFY((button = findVisualChild(page, QLatin1String(name))) != nullptr);
            QObject* tip = button->findChild<QObject*>(QStringLiteral("hoverTip"));
            QVERIFY2(tip != nullptr, name);
            QCOMPARE(tip->property("text").toString(), button->property("text").toString());
        }

        // Apply built-in and user easing preset and verify settings update.
        QObject* placementCtx = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                   QStringLiteral("PlacementContext"));
        QVERIFY(placementCtx != nullptr);
        QObject* liveSettings = placementCtx->property("settings").value<QObject*>();
        QVERIFY(liveSettings != nullptr);
        QVERIFY(QMetaObject::invokeMethod(builtInApply, "clicked"));
        QVERIFY(QMetaObject::invokeMethod(userEasingApply, "clicked"));
        QTRY_COMPARE(liveSettings->property("animationEasingCurve").toString(), QStringLiteral("0.20,0.80,0.40,1.00"));
        QTRY_COMPARE(liveSettings->property("animationDuration").toInt(), 240);

        // Delete confirmation modal: Cancel keeps preset and restores focus; Accept deletes preset and moves focus to
        // fallback.
        QQuickItem* easingToggle = nullptr;
        QTRY_VERIFY((easingToggle = findVisualChild(page, QStringLiteral("easingPresetsToggleButton"))) != nullptr);
        deleteEasingBtn->forceActiveFocus();
        QTRY_VERIFY(deleteEasingBtn->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(deleteEasingBtn, "clicked"));

        QObject* deletePopup = page->findChild<QObject*>(QStringLiteral("deletePresetPopup"));
        QVERIFY(deletePopup != nullptr);
        QTRY_COMPARE(deletePopup->property("opened").toBool(), true);
        auto* deleteCard = qobject_cast<QQuickItem*>(deletePopup->property("contentItem").value<QObject*>());
        QVERIFY(deleteCard != nullptr);
        QCOMPARE(deleteCard->property("defaultAnswer").toString(), QStringLiteral("reject"));

        // Cancel preserves the user preset and restores focus.
        QVERIFY(QMetaObject::invokeMethod(deleteCard, "rejected"));
        QTRY_COMPARE(deletePopup->property("opened").toBool(), false);
        QTRY_VERIFY(deleteEasingBtn->hasActiveFocus());
        QCOMPARE(page->property("_easingUserPresets").toList().size(), 1);

        // Re-open and confirm delete -> detached grandchild does not swallow focus; fallback toggle takes focus.
        QVERIFY(QMetaObject::invokeMethod(deleteEasingBtn, "clicked"));
        QTRY_COMPARE(deletePopup->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(deleteCard, "accepted"));
        QTRY_COMPARE(deletePopup->property("opened").toBool(), false);
        QTRY_COMPARE(page->property("_easingUserPresets").toList().size(), 0);
        QTRY_VERIFY(easingToggle->hasActiveFocus());

        // Stray accepted() while closed must be a no-op (single-submit guard).
        QVERIFY(QMetaObject::invokeMethod(deleteCard, "accepted"));
        QCOMPARE(page->property("_springUserPresets").toList().size(), 1);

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

        QObject* curveDialog = editor->findChild<QObject*>(QStringLiteral("curveEditorDialog"));
        QVERIFY(curveDialog != nullptr);
        QTRY_COMPARE(curveDialog->property("opened").toBool(), true);
        // Verify popup stays strictly clamped inside window - 2 * margins.
        const qreal dialogW = curveDialog->property("width").toReal();
        const qreal dialogH = curveDialog->property("height").toReal();
        QVERIFY(dialogW > 0 && dialogW <= 900.0 - 16.0);
        QVERIFY(dialogH > 0 && dialogH <= 640.0 - 16.0);

        auto* dialogCard = qobject_cast<QQuickItem*>(curveDialog->property("contentItem").value<QObject*>());
        QVERIFY(dialogCard != nullptr);

        // Pick Elastic preset (index 9) and verify amplitude/period sliders become visible.
        QQuickItem* presetCombo = nullptr;
        QTRY_VERIFY((presetCombo = findVisualChild(dialogCard, QStringLiteral("dialogCurvePresetCombo"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(presetCombo, "activated", Q_ARG(int, 9)));
        QQuickItem* ampSlider = nullptr;
        QQuickItem* periodSlider = nullptr;
        QTRY_VERIFY((ampSlider = findVisualChild(dialogCard, QStringLiteral("amplitudeSlider"))) != nullptr);
        QTRY_VERIFY((periodSlider = findVisualChild(dialogCard, QStringLiteral("periodSlider"))) != nullptr);
        QTRY_VERIFY(ampSlider->isVisible());
        QTRY_VERIFY(periodSlider->isVisible());

        // Custom bezier edit via EasingPreview.curveEdited signal.
        QQuickItem* easingPreview = nullptr;
        QTRY_VERIFY((easingPreview = findVisualChild(dialogCard, QStringLiteral("easingPreviewInDialog"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(easingPreview, "curveEdited",
                                          Q_ARG(QString, QStringLiteral("0.25,0.90,0.45,1.00"))));

        // Save current curve as user preset inline without closing the dialog.
        QQuickItem* saveAsBtn = nullptr;
        QTRY_VERIFY((saveAsBtn = findVisualChild(dialogCard, QStringLiteral("saveAsPresetButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(saveAsBtn, "clicked"));
        QQuickItem* saveField = nullptr;
        QTRY_VERIFY((saveField = findVisualChild(dialogCard, QStringLiteral("savePresetNameField"))) != nullptr);
        QTRY_VERIFY(saveField->isVisible());
        QTRY_VERIFY(saveField->hasActiveFocus());
        for (const char* name : {"confirmSavePresetButton", "cancelSavePresetButton"}) {
            QQuickItem* button = findVisualChild(dialogCard, QLatin1String(name));
            QVERIFY2(button != nullptr, name);
            QObject* tip = button->findChild<QObject*>(QStringLiteral("hoverTip"));
            QVERIFY2(tip != nullptr, name);
            QCOMPARE(tip->property("text").toString(), button->property("text").toString());
        }
        // Rejected preset name keeps savePresetNameField visible with its text intact.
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

        // The card shows the focus ring only when the button that opened the field showed the focus.
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        QVERIFY(!dialogCard->property("visualFocus").toBool());
        saveAsBtn->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(saveField->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        QVERIFY(dialogCard->property("visualFocus").toBool());
        QCOMPARE(curveDialog->property("opened").toBool(), true);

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

        QQuickItem* springPreview = nullptr;
        QQuickItem* springCombo = nullptr;
        QQuickItem* omegaSlider = nullptr;
        QQuickItem* zetaSlider = nullptr;
        QTRY_VERIFY((springPreview = findVisualChild(dialogCard, QStringLiteral("springPreviewInDialog"))) != nullptr);
        QTRY_VERIFY(springPreview->isVisible());
        QTRY_VERIFY((springCombo = findVisualChild(dialogCard, QStringLiteral("springPresetCombo"))) != nullptr);
        QTRY_VERIFY((omegaSlider = findVisualChild(dialogCard, QStringLiteral("springOmegaSlider"))) != nullptr);
        QTRY_VERIFY((zetaSlider = findVisualChild(dialogCard, QStringLiteral("springZetaSlider"))) != nullptr);

        QVERIFY(QMetaObject::invokeMethod(springCombo, "activated", Q_ARG(int, 2))); // Bouncy (10, 0.5)
        omegaSlider->setProperty("value", 16.0);
        QVERIFY(QMetaObject::invokeMethod(omegaSlider, "moved"));
        zetaSlider->setProperty("value", 0.65);
        QVERIFY(QMetaObject::invokeMethod(zetaSlider, "moved"));

        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QTRY_COMPARE(curveDialog->property("opened").toBool(), false);
        QVERIFY(qAbs(editor->property("springOmega").toReal() - 16.0) < 0.01);
        QVERIFY(qAbs(editor->property("springZeta").toReal() - 0.65) < 0.01);
        QTRY_VERIFY(customizeBtn->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* generalCtrl = h.controller(QStringLiteral("animations-general"));
        auto* simpleCtrl = h.controller(QStringLiteral("animations-simple"));
        auto* presetsCtrl = h.controller(QStringLiteral("animations-presets"));
        QVERIFY(generalCtrl != nullptr);
        QVERIFY(simpleCtrl != nullptr);
        QVERIFY(presetsCtrl != nullptr);

        QObject* shadersPart = partOf(h, QStringLiteral("animations-presets"), "shaders");
        QVERIFY(shadersPart != nullptr);
        const auto cleanupPresets = qScopeGuard([shadersPart]() {
            QMetaObject::invokeMethod(shadersPart, "removeUserPreset", Q_ARG(QString, QStringLiteral("Snappy Expo")));
        });
        bool seeded = false;
        QVariantMap samplePreset;
        samplePreset.insert(QStringLiteral("curve"), QStringLiteral("0.22,1.00,0.36,1.00"));
        samplePreset.insert(QStringLiteral("duration"), 180);
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "addUserPreset", Q_RETURN_ARG(bool, seeded),
                                          Q_ARG(QString, QStringLiteral("Snappy Expo")),
                                          Q_ARG(QVariantMap, samplePreset)));
        QVERIFY(seeded);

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

        renderPage(h.qmlSource(QStringLiteral("animations-presets")), presetsCtrl, true,
                   QStringLiteral("animations-presets-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("animations-presets")), presetsCtrl, false,
                   QStringLiteral("animations-presets-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementAnimationsCurvesGeneralPages)
#include "test_placement_animations_curves_general_pages.moc"
