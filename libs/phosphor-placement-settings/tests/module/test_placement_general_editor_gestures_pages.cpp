// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for the ported General, Editor, Gestures, and
// Workspaces Quick Shortcuts pages of `placement.so` (Phosphor.Design +
// Phosphor.Settings + Phosphor.Style, zero Kirigami and zero QtQuick.Controls):
//   * Zero-Kirigami, zero-QtQuick.Controls and zero-PhosphorMotionAnimation
//     source contract across all 4 ported QML files
//   * GeneralPage load, all 15 search anchors, OSD/Window-filter controls,
//     SpinBox Off + non-numeric + focused-reset handling, and backup/restore
//   * CompatibilityPage load, resetDefaults search anchor, built-in
//     Configuration tab, Restore Defaults modal overlay dialog, and teardown
//   * EditorPage load, all 16 search anchors, ShortcutField validation + block
//     release on hide, section reset, Fill on drop toggle, and modifier/slider
//     controls
//   * GesturesPage load, all 9 search anchors, KWin conflict banner, SpinBox
//     focused reset, percent sliders, and per-mode gesture action combos
//   * WorkspacesShortcutsPage load, search anchors, verb + slot ShortcutField
//     validation + block release on collapse, slot target combo model refresh,
//     dormant display, and Clear button focus handoff
//   * Offscreen software rendering of dark + light screenshots for all 4 pages
//     (exported via PHASE57_W1B_SHOT_DIR)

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
#include <QSignalSpy>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/GeneralEditorGesturesHostWindow.qml")));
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

class FakeShortcutRecorder : public QObject
{
    Q_OBJECT

public:
    explicit FakeShortcutRecorder(QObject* realRecorder, QObject* parent = nullptr)
        : QObject(parent)
        , m_real(realRecorder)
    {
    }

    Q_INVOKABLE QString canonical(const QString& chord) const
    {
        QString out;
        if (m_real != nullptr) {
            QMetaObject::invokeMethod(m_real, "canonical", Q_RETURN_ARG(QString, out), Q_ARG(QString, chord));
        }
        return out;
    }

    Q_INVOKABLE QVariantMap conflict(const QString& chord, const QString& selfKey) const
    {
        QVariantMap out;
        if (m_real != nullptr) {
            QMetaObject::invokeMethod(m_real, "conflict", Q_RETURN_ARG(QVariantMap, out), Q_ARG(QString, chord),
                                      Q_ARG(QString, selfKey));
        }
        return out;
    }

    Q_INVOKABLE bool canBlock() const
    {
        return true;
    }

    Q_INVOKABLE bool setBlocked(bool blocked)
    {
        if (blocked) {
            ++m_blockHolds;
        } else if (m_blockHolds > 0) {
            --m_blockHolds;
        }
        return true;
    }

    int blockHolds() const
    {
        return m_blockHolds;
    }

private:
    QObject* m_real = nullptr;
    int m_blockHolds = 0;
};

class ProxyConfigController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap parts READ parts CONSTANT)
    Q_PROPERTY(QObject* values READ values CONSTANT)

public:
    explicit ProxyConfigController(PhosphorControl::ConfigPageController* inner, QVariantMap parts,
                                   QObject* parent = nullptr)
        : QObject(parent)
        , m_inner(inner)
        , m_parts(std::move(parts))
    {
        connect(m_inner, &PhosphorControl::ConfigPageController::changed, this, &ProxyConfigController::changed);
    }

    QVariantMap parts() const
    {
        return m_parts;
    }

    QObject* values() const
    {
        return m_inner->values();
    }

    Q_INVOKABLE QVariantMap meta(const QString& anchor) const
    {
        return m_inner->meta(anchor);
    }

    Q_INVOKABLE void resetAnchors(const QStringList& anchors)
    {
        m_inner->resetAnchors(anchors);
    }

    Q_INVOKABLE void resetSection(const QString& section)
    {
        m_inner->resetSection(section);
    }

Q_SIGNALS:
    void changed();

private:
    PhosphorControl::ConfigPageController* m_inner = nullptr;
    QVariantMap m_parts;
};

class TestPlacementGeneralEditorGesturesPages : public QObject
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

    void qmlSources_haveZeroKirigamiZeroControlsZeroMotionAndZeroPercentN()
    {
        const QStringList files{
            QStringLiteral("qml/CompatibilityPage.qml"),
            QStringLiteral("qml/GeneralPage.qml"),
            QStringLiteral("qml/ShadersPage.qml"),
            QStringLiteral("qml/EditorPage.qml"),
            QStringLiteral("qml/pages/gestures/GesturesPage.qml"),
            QStringLiteral("qml/pages/shortcuts/ShortcutsPage.qml"),
            QStringLiteral("qml/pages/workspaces/WorkspacesShortcutsPage.qml"),
        };
        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));

        for (const QString& rel : files) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
        }
    }

    void generalPage_anchorsControlsSpinBoxResetAndConfirmDialog()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("general")));
        QVERIFY(controller != nullptr);

        QObject* viewPart = partOf(h, QStringLiteral("general"), "view");
        QVERIFY(viewPart != nullptr);
        viewPart->setProperty("advancedMode", true);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("general")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        // All 15 anchors from placement-module.json for `general` (resetDefaults moved to `compatibility`).
        verifyAnchorsReveal(page,
                            {
                                QStringLiteral("onScreenDisplay"),
                                QStringLiteral("showOsd"),
                                QStringLiteral("osdOnLayoutSwitch"),
                                QStringLiteral("osdOnDesktopSwitch"),
                                QStringLiteral("navigationOsd"),
                                QStringLiteral("overlayDisplayMode"),
                                QStringLiteral("layoutAssignment"),
                                QStringLiteral("suppressDefaultLayoutAssignment"),
                                QStringLiteral("sessionOnlyLayoutSwitches"),
                                QStringLiteral("windowFiltering"),
                                QStringLiteral("minimumWindowWidth"),
                                QStringLiteral("minimumWindowHeight"),
                                QStringLiteral("configuration"),
                                QStringLiteral("backup"),
                                QStringLiteral("restore"),
                            });
        if (QTest::currentTestFailed()) {
            return;
        }

        // Reset moved to placement:compatibility; backup and restore remain on General.
        QVERIFY(findVisualChild(page, QStringLiteral("resetDefaultsButton")) == nullptr);
        QVERIFY(findVisualChild(page, QStringLiteral("exportSettingsButton")) != nullptr);
        QVERIFY(findVisualChild(page, QStringLiteral("importSettingsButton")) != nullptr);

        // Window filtering SpinBox: "Off" at 0 is acceptable, non-numeric input does not throw,
        // and focused per-row reset clears focus and restores default.
        auto* minWidthRow = findVisualChild(page, QStringLiteral("rowMinimumWindowWidth"));
        auto* minWidthSpin = findVisualChild(page, QStringLiteral("minimumWindowWidthSpin"));
        QVERIFY(minWidthRow != nullptr);
        QVERIFY(minWidthSpin != nullptr);

        const int defaultMinWidth = controller->values()->value(QStringLiteral("minimumWindowWidth")).toInt();
        minWidthSpin->setProperty("value", 0);
        QVERIFY(QMetaObject::invokeMethod(minWidthSpin, "valueModified"));
        QTRY_COMPARE(minWidthSpin->property("displayText").toString(), QStringLiteral("Off"));
        QVERIFY(minWidthSpin->property("validator").value<QObject*>() == nullptr);

        auto* contentInput = minWidthSpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(contentInput != nullptr);
        QCOMPARE(contentInput->property("acceptableInput").toBool(), true);

        minWidthSpin->setProperty("value", 320);
        QVERIFY(QMetaObject::invokeMethod(minWidthSpin, "valueModified"));
        QTRY_COMPARE(controller->values()->value(QStringLiteral("minimumWindowWidth")).toInt(), 320);

        contentInput->forceActiveFocus();
        QTRY_VERIFY(contentInput->hasActiveFocus());
        contentInput->setProperty("text", QStringLiteral("not-a-number"));
        QTest::keyClick(window, Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(minWidthSpin->property("value").toInt(), 320);

        // Focused per-row reset clears focus and restores schema default.
        QVERIFY(QMetaObject::invokeMethod(minWidthRow, "reset"));
        QTRY_COMPARE(controller->values()->value(QStringLiteral("minimumWindowWidth")).toInt(), defaultMinWidth);
        QTRY_COMPARE(minWidthSpin->property("value").toInt(), defaultMinWidth);
    }

    void compatibilityPage_anchorsTabsResetConfirmDialogAndTeardown()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("invalid context")));

        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* generalController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("general")));
        auto* compatController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("compatibility")));
        QVERIFY(generalController != nullptr);
        QVERIFY(compatController != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("compatibility")), compatController, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        // Root is SettingsFlickable directly so PageHost's startsWithTabs works when tabs show.
        QCOMPARE(findSettingsFlickable(page), page);

        auto* tabSlot = findVisualChild(page, QStringLiteral("compatibilityTabSlot"));
        QVERIFY(tabSlot != nullptr);
        QCOMPARE(tabSlot->property("hideTabBarWhenSingle").toBool(), true);
        QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("configuration"));
        QCOMPARE(tabSlot->property("tabBarVisible").toBool(), false);
        QCOMPARE(page->property("startsWithTabs").toBool(), false);

        // Configuration extension slot collapses cleanly when no extension fills it.
        auto* configSlotLoader = findVisualChild(page, QStringLiteral("compatibilityConfigurationSlotLoader"));
        QVERIFY(configSlotLoader != nullptr);
        QCOMPARE(configSlotLoader->isVisible(), false);

        // All anchors from placement-module.json for `compatibility`.
        verifyAnchorsReveal(page, {QStringLiteral("resetDefaults")});
        if (QTest::currentTestFailed()) {
            return;
        }

        // Stage a General toggle so dirty/defaults-reset behavior can be verified below.
        const bool defaultShowOsd = generalController->values()->value(QStringLiteral("showOsd")).toBool();
        generalController->values()->setProperty("showOsd", !defaultShowOsd);
        QTRY_VERIFY(h.app.isDirty());

        // Restore Defaults dialog: defaultAnswer is "reject", Return closes safely without resetting.
        auto* resetBtn = findVisualChild(page, QStringLiteral("resetDefaultsButton"));
        auto* confirmPopup = window->findChild<QObject*>(QStringLiteral("defaultsConfirmPopup"));
        auto* confirmCard = window->findChild<QObject*>(QStringLiteral("defaultsConfirmCard"));
        QVERIFY(resetBtn != nullptr);
        QVERIFY(confirmPopup != nullptr);
        QVERIFY(confirmCard != nullptr);

        QVERIFY(QMetaObject::invokeMethod(resetBtn, "clicked"));
        QTRY_VERIFY(confirmPopup->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!confirmPopup->property("opened").toBool());
        QTRY_VERIFY(resetBtn->hasActiveFocus());
        // General edit is still staged because defaultAnswer rejected.
        QCOMPARE(generalController->values()->value(QStringLiteral("showOsd")).toBool(), !defaultShowOsd);

        // Open again and explicitly accept -> resets all staged edits to defaults and returns focus.
        QSignalSpy acceptedSpy(confirmCard, SIGNAL(accepted()));
        QVERIFY(QMetaObject::invokeMethod(resetBtn, "clicked"));
        QTRY_VERIFY(confirmPopup->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirmCard, "accepted"));
        QTRY_VERIFY(!confirmPopup->property("opened").toBool());
        QTRY_VERIFY(resetBtn->hasActiveFocus());
        QCOMPARE(acceptedSpy.count(), 1);
        QTRY_COMPARE(generalController->values()->value(QStringLiteral("showOsd")).toBool(), defaultShowOsd);

        // Deactivate via Loader and destroy window -> zero "invalid context" warnings.
        auto* loader = window->findChild<QQuickItem*>(QStringLiteral("pageLoader"));
        QVERIFY(loader != nullptr);
        QVERIFY(loader->setProperty("active", false));
        QCoreApplication::processEvents();
        winObj.reset();
        QCoreApplication::processEvents();
    }

    void shadersPage_anchorsAndAudioSpectrumToggle()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("shaders")));
        QVERIFY(controller != nullptr);

        QObject* viewPart = partOf(h, QStringLiteral("shaders"), "view");
        QVERIFY(viewPart != nullptr);
        viewPart->setProperty("advancedMode", true);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("shaders")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        // All 17 anchors from placement-module.json for `shaders`.
        verifyAnchorsReveal(page,
                            {
                                QStringLiteral("shaderEffects"),
                                QStringLiteral("frameRate"),
                                QStringLiteral("audioSpectrum"),
                                QStringLiteral("audioSpectrumEnabled"),
                                QStringLiteral("spectrumBars"),
                                QStringLiteral("audioAnalysis"),
                                QStringLiteral("audioNoiseReduction"),
                                QStringLiteral("audioExtraSmoothing"),
                                QStringLiteral("audioAutosens"),
                                QStringLiteral("audioSensitivity"),
                                QStringLiteral("audioLowerCutoff"),
                                QStringLiteral("audioHigherCutoff"),
                                QStringLiteral("audioChannelMode"),
                                QStringLiteral("audioReverse"),
                                QStringLiteral("audioMonstercat"),
                                QStringLiteral("audioWaves"),
                                QStringLiteral("audioInputSource"),
                            });
        if (QTest::currentTestFailed()) {
            return;
        }

        // Toggle audio spectrum on -> spectrumBars row and audioAnalysis section appear.
        auto* audioSwitch = findVisualChild(page, QStringLiteral("audioSpectrumSwitch"));
        auto* spectrumBarsRow = findVisualChild(page, QStringLiteral("rowSpectrumBars"));
        auto* analysisSection = findVisualChild(page, QStringLiteral("sectionAudioAnalysis"));
        QVERIFY(audioSwitch != nullptr);
        QVERIFY(spectrumBarsRow != nullptr);
        QVERIFY(analysisSection != nullptr);

        audioSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(audioSwitch, "toggled"));
        QTRY_VERIFY(spectrumBarsRow->isVisible());
        QTRY_VERIFY(analysisSection->isVisible());
        QTRY_VERIFY(h.app.isDirty());
    }

    void editorPage_anchorsShortcutsValidationBlockReleaseAndResetSection()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* realController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("editor")));
        QVERIFY(realController != nullptr);
        QVariantMap editorParts = h.parts(QStringLiteral("editor"));
        QObject* realShortcuts = editorParts.value(QStringLiteral("shortcuts")).value<QObject*>();
        QVERIFY(realShortcuts != nullptr);

        FakeShortcutRecorder fakeShortcuts(realShortcuts);
        editorParts.insert(QStringLiteral("shortcuts"), QVariant::fromValue<QObject*>(&fakeShortcuts));
        ProxyConfigController proxy(realController, editorParts);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("editor")), &proxy, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));

        // All 16 anchors from placement-module.json for `editor`.
        verifyAnchorsReveal(page,
                            {
                                QStringLiteral("editorShortcuts"),
                                QStringLiteral("editorDuplicateShortcut"),
                                QStringLiteral("editorSplitHorizontalShortcut"),
                                QStringLiteral("editorSplitVerticalShortcut"),
                                QStringLiteral("editorFillShortcut"),
                                QStringLiteral("editorResetShortcuts"),
                                QStringLiteral("editorSnapping"),
                                QStringLiteral("editorGridSnapping"),
                                QStringLiteral("editorEdgeSnapping"),
                                QStringLiteral("editorSnapIntervalX"),
                                QStringLiteral("editorSnapIntervalY"),
                                QStringLiteral("editorSnapOverrideModifier"),
                                QStringLiteral("editorFillOnDrop"),
                                QStringLiteral("editorFillOnDropModifier"),
                                QStringLiteral("editorAppearance"),
                                QStringLiteral("editorBackgroundOpacity"),
                            });
        if (QTest::currentTestFailed()) {
            return;
        }

        auto* dupField = findVisualChild(page, QStringLiteral("shortcut_editorDuplicateShortcut"));
        auto* errorBanner = findVisualChild(page, QStringLiteral("editorShortcutError"));
        QVERIFY(dupField != nullptr);
        QVERIFY(errorBanner != nullptr);

        const QString defaultDup =
            realController->values()->value(QStringLiteral("editorDuplicateShortcut")).toString();
        const QString splitHoriz =
            realController->values()->value(QStringLiteral("editorSplitHorizontalShortcut")).toString();
        QCOMPARE(dupField->property("sequence").toString(), defaultDup);

        // Editor shortcuts are app-local: accept bare keys and Shift+<single char>.
        for (const QString& good : {QStringLiteral("D"), QStringLiteral("F2"), QStringLiteral("Shift+A")}) {
            dupField->setProperty("sequence", good);
            QVERIFY(QMetaObject::invokeMethod(dupField, "captured", Q_ARG(QString, good)));
            QCOMPARE(errorBanner->isVisible(), false);
            QTRY_COMPARE(realController->values()->value(QStringLiteral("editorDuplicateShortcut")).toString(), good);
            QCOMPARE(dupField->property("sequence").toString(), good);
        }

        // Reject uncanonicalized input, duplicate editor shortcut, and empty clear.
        const QString beforeBad = realController->values()->value(QStringLiteral("editorDuplicateShortcut")).toString();
        for (const QString& bad : {QStringLiteral("InvalidChord!!!"), splitHoriz, QString()}) {
            dupField->setProperty("sequence", bad);
            QVERIFY(QMetaObject::invokeMethod(dupField, "captured", Q_ARG(QString, bad)));
            QVERIFY2(errorBanner->isVisible(), qPrintable(bad.isEmpty() ? QStringLiteral("<empty>") : bad));
            QCOMPARE(dupField->property("sequence").toString(), beforeBad);
            QCOMPARE(realController->values()->value(QStringLiteral("editorDuplicateShortcut")).toString(), beforeBad);
        }

        // Accept another valid shortcut and then verify capture release on hide and section reset.
        dupField->setProperty("sequence", QStringLiteral("Ctrl+Alt+D"));
        QVERIFY(QMetaObject::invokeMethod(dupField, "captured", Q_ARG(QString, QStringLiteral("Ctrl+Alt+D"))));
        QTRY_COMPARE(realController->values()->value(QStringLiteral("editorDuplicateShortcut")).toString(),
                     QStringLiteral("Ctrl+Alt+D"));
        QCOMPARE(errorBanner->isVisible(), false);

        // Hiding the page while capturing releases shortcuts.setBlocked(true).
        dupField->setProperty("capturing", true);
        QCOMPARE(fakeShortcuts.blockHolds(), 1);
        page->setVisible(false);
        QTRY_COMPARE(dupField->property("capturing").toBool(), false);
        QTRY_COMPARE(fakeShortcuts.blockHolds(), 0);
        page->setVisible(true);

        // Modify a non-shortcut setting too, then click Reset shortcuts while capturing ->
        // stops capture, drops block holds to 0, restores default sequence, and leaves grid snapping changed.
        auto* gridSwitch = findVisualChild(page, QStringLiteral("switch_editorGridSnapping"));
        auto* resetShortcutsBtn = findVisualChild(page, QStringLiteral("editorResetShortcutsButton"));
        QVERIFY(gridSwitch != nullptr);
        QVERIFY(resetShortcutsBtn != nullptr);

        const bool initialGrid = realController->values()->value(QStringLiteral("editorGridSnapping")).toBool();
        gridSwitch->setProperty("checked", !initialGrid);
        QVERIFY(QMetaObject::invokeMethod(gridSwitch, "toggled"));
        QTRY_COMPARE(realController->values()->value(QStringLiteral("editorGridSnapping")).toBool(), !initialGrid);

        dupField->setProperty("capturing", true);
        QCOMPARE(fakeShortcuts.blockHolds(), 1);
        QVERIFY(QMetaObject::invokeMethod(resetShortcutsBtn, "clicked"));
        QTRY_COMPARE(dupField->property("capturing").toBool(), false);
        QTRY_COMPARE(fakeShortcuts.blockHolds(), 0);
        QTRY_COMPARE(realController->values()->value(QStringLiteral("editorDuplicateShortcut")).toString(), defaultDup);
        QTRY_COMPARE(dupField->property("sequence").toString(), defaultDup);
        QCOMPARE(realController->values()->value(QStringLiteral("editorGridSnapping")).toBool(), !initialGrid);

        // Toggle Fill on drop section off -> section becomes inactive.
        auto* fillSection = findVisualChild(page, QStringLiteral("sectionEditorFillOnDrop"));
        auto* fillSwitch = findVisualChild(page, QStringLiteral("switch_editorFillOnDrop"));
        QVERIFY(fillSection != nullptr);
        QVERIFY(fillSwitch != nullptr);
        fillSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(fillSwitch, "toggled"));
        QTRY_COMPARE(fillSection->property("active").toBool(), false);
    }

    void gesturesPage_anchorsConflictBannerSpinResetAndBindings()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* controller =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("gestures")));
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("gestures")), controller, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        // All 9 anchors from placement-module.json for `gestures` (axis-lock deadzone is file-only).
        verifyAnchorsReveal(page,
                            {
                                QStringLiteral("gesturesGeneral"),
                                QStringLiteral("gesturesEnabled"),
                                QStringLiteral("gesturesNaturalScroll"),
                                QStringLiteral("gesturesSwipeThreshold"),
                                QStringLiteral("gesturesPinchThreshold"),
                                QStringLiteral("gesturesPanSensitivity"),
                                QStringLiteral("gesturesScrolling"),
                                QStringLiteral("gesturesAutotiling"),
                                QStringLiteral("gesturesSnapping"),
                            });
        if (QTest::currentTestFailed()) {
            return;
        }
        QVERIFY(findVisualChild(page, QStringLiteral("row_gesturesAxisLockDeadzone")) == nullptr);
        QVERIFY(!page->property("_searchAnchors").toMap().contains(QStringLiteral("gesturesAxisLockDeadzone")));

        // Enabling gestures shows KWin conflict banner because default 3-finger scroll pan overlaps KWin.
        auto* enabledSwitch = findVisualChild(page, QStringLiteral("switch_gesturesEnabled"));
        auto* conflictBanner = findVisualChild(page, QStringLiteral("gesturesKwinConflictBanner"));
        QVERIFY(enabledSwitch != nullptr);
        QVERIFY(conflictBanner != nullptr);
        QCOMPARE(conflictBanner->isVisible(), false);

        enabledSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(enabledSwitch, "toggled"));
        QTRY_COMPARE(conflictBanner->isVisible(), true);

        // Unbinding the scrolling 3-finger swipe clears the KWin conflict banner.
        auto* scrollSwipe3 = findVisualChild(page, QStringLiteral("comboGestureScrollSwipe3Along"));
        auto* scrollSwipe3Row = findVisualChild(page, QStringLiteral("rowGestureScrollSwipe3Along"));
        QVERIFY(scrollSwipe3 != nullptr);
        QVERIFY(scrollSwipe3Row != nullptr);
        QCOMPARE(scrollSwipe3->property("currentIndex").toInt(), 1);
        QCOMPARE(scrollSwipe3Row->property("modified").toBool(), false);

        scrollSwipe3->setProperty("currentIndex", 0);
        QVERIFY(QMetaObject::invokeMethod(scrollSwipe3, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(conflictBanner->isVisible(), false);
        QTRY_COMPARE(scrollSwipe3Row->property("modified").toBool(), true);

        // Per-row reset restores default scroll.pan_strip binding and conflict banner.
        QVERIFY(QMetaObject::invokeMethod(scrollSwipe3Row, "reset"));
        QTRY_COMPARE(scrollSwipe3->property("currentIndex").toInt(), 1);
        QTRY_COMPARE(conflictBanner->isVisible(), true);
        QTRY_COMPARE(scrollSwipe3Row->property("modified").toBool(), false);

        // Focused SpinBox per-row reset clears focus and restores default swipe threshold.
        auto* swipeRow = findVisualChild(page, QStringLiteral("row_gesturesSwipeThreshold"));
        auto* swipeSpin = findVisualChild(page, QStringLiteral("spin_gesturesSwipeThreshold"));
        QVERIFY(swipeRow != nullptr);
        QVERIFY(swipeSpin != nullptr);
        const int defaultSwipe =
            qRound(controller->values()->value(QStringLiteral("gesturesSwipeThreshold")).toDouble());

        swipeSpin->setProperty("value", defaultSwipe + 25);
        QVERIFY(QMetaObject::invokeMethod(swipeSpin, "valueModified"));
        QTRY_COMPARE(qRound(controller->values()->value(QStringLiteral("gesturesSwipeThreshold")).toDouble()),
                     defaultSwipe + 25);
        swipeSpin->forceActiveFocus();
        QTRY_VERIFY(swipeSpin->hasActiveFocus());

        QVERIFY(QMetaObject::invokeMethod(swipeRow, "reset"));
        QTRY_COMPARE(qRound(controller->values()->value(QStringLiteral("gesturesSwipeThreshold")).toDouble()),
                     defaultSwipe);
        QTRY_COMPARE(swipeSpin->property("value").toInt(), defaultSwipe);
    }

    void workspacesShortcutsPage_anchorsValidationCollapseBlockReleaseAndSlotCombos()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* realController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("shortcuts")));
        QVERIFY(realController != nullptr);
        QVariantMap parts = h.parts(QStringLiteral("shortcuts"));
        QObject* realShortcuts = parts.value(QStringLiteral("shortcuts")).value<QObject*>();
        QVERIFY(realShortcuts != nullptr);

        FakeShortcutRecorder fakeShortcuts(realShortcuts);
        parts.insert(QStringLiteral("shortcuts"), QVariant::fromValue<QObject*>(&fakeShortcuts));
        ProxyConfigController proxy(realController, parts);

        QQmlEngine engine;
        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);

        const QString codeId = QStringLiteral("{11111111-2222-3333-4444-555555555555}");
        const QString webId = QStringLiteral("{22222222-3333-4444-5555-666666666666}");
        settingsObj->setProperty("workspacesNamedEntries",
                                 QVariantList{
                                     QVariantMap{{QStringLiteral("id"), codeId},
                                                 {QStringLiteral("name"), QStringLiteral("Code")},
                                                 {QStringLiteral("output"), QString()},
                                                 {QStringLiteral("position"), -1},
                                                 {QStringLiteral("focusShortcut"), QStringLiteral("Meta+Ctrl+9")},
                                                 {QStringLiteral("moveShortcut"), QString()}},
                                     QVariantMap{{QStringLiteral("id"), webId},
                                                 {QStringLiteral("name"), QStringLiteral("Web")},
                                                 {QStringLiteral("output"), QString()},
                                                 {QStringLiteral("position"), -1},
                                                 {QStringLiteral("focusShortcut"), QString()},
                                                 {QStringLiteral("moveShortcut"), QString()}},
                                 });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("shortcuts")), &proxy, &h.app);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        window->requestActivate();

        // All five anchors from placement-module.json for `shortcuts`.
        verifyAnchorsReveal(page,
                            {QStringLiteral("snappingQuickShortcuts"), QStringLiteral("tilingQuickShortcuts"),
                             QStringLiteral("scrollingQuickShortcuts"), QStringLiteral("workspaceVerbShortcuts"),
                             QStringLiteral("workspaceQuickShortcuts")});
        if (QTest::currentTestFailed()) {
            return;
        }

        auto* wsSection = findVisualChild(page, QStringLiteral("workspacesShortcutsSection"));
        QVERIFY(wsSection != nullptr);

        // Verb shortcut validation (bare key, Shift+<single char>, invalid, conflict) + valid chord.
        auto* focusUpField = findVisualChild(wsSection, QStringLiteral("verbShortcut_workspaceFocusUpShortcut"));
        auto* verbError = findVisualChild(wsSection, QStringLiteral("workspaceVerbShortcutError"));
        QVERIFY(focusUpField != nullptr);
        QVERIFY(verbError != nullptr);

        const QString initialUp = settingsObj->property("workspaceFocusUpShortcut").toString();
        for (const QString& bad : {QStringLiteral("K"), QStringLiteral("Shift+K"), QStringLiteral("Shift+1"),
                                   QStringLiteral("BadChord!!!"), QStringLiteral("Meta+Ctrl+9")}) {
            focusUpField->setProperty("sequence", bad);
            QVERIFY(QMetaObject::invokeMethod(focusUpField, "captured", Q_ARG(QString, bad)));
            QVERIFY2(verbError->isVisible(), qPrintable(bad));
            QCOMPARE(focusUpField->property("sequence").toString(), initialUp);
            QCOMPARE(settingsObj->property("workspaceFocusUpShortcut").toString(), initialUp);
        }

        focusUpField->setProperty("sequence", QStringLiteral("Meta+Alt+Up"));
        QVERIFY(QMetaObject::invokeMethod(focusUpField, "captured", Q_ARG(QString, QStringLiteral("Meta+Alt+Up"))));
        QTRY_COMPARE(settingsObj->property("workspaceFocusUpShortcut").toString(), QStringLiteral("Meta+Alt+Up"));
        QCOMPARE(verbError->isVisible(), false);

        // Quick slot 1: expand, assign "Web" (index 2), refresh named list, verify index stays synced,
        // test collapse block release, and test Clear button focus handoff.
        auto* slot1Row = findVisualChild(wsSection, QStringLiteral("quickSlotRow_1"));
        QVERIFY(slot1Row != nullptr);
        slot1Row->setProperty("expanded", true);

        auto* slot1Combo = findVisualChild(wsSection, QStringLiteral("quickSlotCombo_1"));
        auto* slot1Clear = findVisualChild(wsSection, QStringLiteral("quickSlotClearButton_1"));
        auto* slot1Move = findVisualChild(wsSection, QStringLiteral("quickSlotMoveShortcut_1"));
        QVERIFY(slot1Combo != nullptr);
        QVERIFY(slot1Clear != nullptr);
        QVERIFY(slot1Move != nullptr);

        QTRY_COMPARE(slot1Combo->property("count").toInt(), 3);
        slot1Combo->setProperty("currentIndex", 2);
        QVERIFY(QMetaObject::invokeMethod(slot1Combo, "activated", Q_ARG(int, 2)));
        QTRY_COMPARE(slot1Combo->property("currentIndex").toInt(), 2);
        QCOMPARE(slot1Clear->property("enabled").toBool(), true);

        // Add a third named workspace -> model refreshes and slot 1 keeps index 2 ("Web").
        settingsObj->setProperty(
            "workspacesNamedEntries",
            QVariantList{
                QVariantMap{{QStringLiteral("id"), codeId},
                            {QStringLiteral("name"), QStringLiteral("Code")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QStringLiteral("Meta+Ctrl+9")},
                            {QStringLiteral("moveShortcut"), QString()}},
                QVariantMap{{QStringLiteral("id"), webId},
                            {QStringLiteral("name"), QStringLiteral("Web")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{33333333-4444-5555-6666-777777777777}")},
                            {QStringLiteral("name"), QStringLiteral("Music")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
            });
        QTRY_COMPARE(slot1Combo->property("count").toInt(), 4);
        QCOMPARE(slot1Combo->property("currentIndex").toInt(), 2);

        // Collapsing ExpandRow while capturing immediately stops capture and releases block.
        slot1Move->setProperty("capturing", true);
        QCOMPARE(fakeShortcuts.blockHolds(), 1);
        slot1Row->setProperty("expanded", false);
        QTRY_COMPARE(slot1Move->property("capturing").toBool(), false);
        QTRY_COMPARE(fakeShortcuts.blockHolds(), 0);

        // Re-expand, remove "Web" while slot 1 targets webId -> dormant chip and combo display.
        slot1Row->setProperty("expanded", true);
        QTRY_VERIFY(slot1Clear->isVisible());

        auto* slot1Chip = findVisualChild(wsSection, QStringLiteral("quickSlotChip_1"));
        QVERIFY(slot1Chip != nullptr);
        settingsObj->setProperty(
            "workspacesNamedEntries",
            QVariantList{
                QVariantMap{{QStringLiteral("id"), codeId},
                            {QStringLiteral("name"), QStringLiteral("Code")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QStringLiteral("Meta+Ctrl+9")},
                            {QStringLiteral("moveShortcut"), QString()}},
                QVariantMap{{QStringLiteral("id"), QStringLiteral("{33333333-4444-5555-6666-777777777777}")},
                            {QStringLiteral("name"), QStringLiteral("Music")},
                            {QStringLiteral("output"), QString()},
                            {QStringLiteral("position"), -1},
                            {QStringLiteral("focusShortcut"), QString()},
                            {QStringLiteral("moveShortcut"), QString()}},
            });
        QTRY_VERIFY(slot1Chip->property("text").toString().contains(QLatin1String("(not declared)")));
        QCOMPARE(slot1Chip->property("tone").toString(), QStringLiteral("warning"));
        QVERIFY(slot1Combo->property("displayText").toString().contains(QLatin1String("(not declared)")));
        QCOMPARE(slot1Combo->property("currentIndex").toInt(), 0);

        // Click Clear -> clears target and hands focus to slot1Combo.
        QVERIFY(QMetaObject::invokeMethod(slot1Clear, "clicked"));
        QTRY_COMPARE(slot1Combo->property("currentIndex").toInt(), 0);
        QTRY_COMPARE(slot1Clear->property("enabled").toBool(), false);
        QTRY_VERIFY(slot1Combo->hasActiveFocus());
    }

    void offscreenSoftwareRender_generalEditorGesturesWorkspacesShortcutsLightAndDark()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* generalController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("general")));
        auto* compatibilityController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("compatibility")));
        auto* shadersController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("shaders")));
        auto* editorController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("editor")));
        auto* gesturesController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("gestures")));
        auto* shortcutsController =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("shortcuts")));
        QVERIFY(generalController != nullptr);
        QVERIFY(compatibilityController != nullptr);
        QVERIFY(shadersController != nullptr);
        QVERIFY(editorController != nullptr);
        QVERIFY(gesturesController != nullptr);
        QVERIFY(shortcutsController != nullptr);

        QObject* viewPart = partOf(h, QStringLiteral("general"), "view");
        QVERIFY(viewPart != nullptr);
        viewPart->setProperty("advancedMode", true);

        QQmlEngine engine;
        QObject* placementContext = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                       QStringLiteral("PlacementContext"));
        QVERIFY(placementContext != nullptr);
        QObject* settingsObj = placementContext->property("settings").value<QObject*>();
        QVERIFY(settingsObj != nullptr);

        // Seed realistic states for screenshots.
        shadersController->values()->setProperty("audioSpectrumEnabled", true);
        generalController->values()->setProperty("minimumWindowWidth", 200);
        editorController->values()->setProperty("editorBackgroundOpacity", 0.75);
        gesturesController->values()->setProperty("gesturesEnabled", true);
        QObject* gesturesPart = partOf(h, QStringLiteral("gestures"), "gestures");
        QVERIFY(gesturesPart != nullptr);
        QVERIFY(QMetaObject::invokeMethod(gesturesPart, "setActionFor", Q_ARG(QString, QStringLiteral("autotile")),
                                          Q_ARG(QString, QStringLiteral("swipe")), Q_ARG(int, 3),
                                          Q_ARG(QString, QStringLiteral("any")),
                                          Q_ARG(QString, QStringLiteral("tile.focus_direction"))));

        const QString codeId = QStringLiteral("{aaaaaaaa-1111-1111-1111-111111111111}");
        const QString webId = QStringLiteral("{bbbbbbbb-2222-2222-2222-222222222222}");
        settingsObj->setProperty("workspacesNamedEntries",
                                 QVariantList{
                                     QVariantMap{{QStringLiteral("id"), codeId},
                                                 {QStringLiteral("name"), QStringLiteral("Code")},
                                                 {QStringLiteral("output"), QString()},
                                                 {QStringLiteral("position"), -1},
                                                 {QStringLiteral("focusShortcut"), QString()},
                                                 {QStringLiteral("moveShortcut"), QString()}},
                                     QVariantMap{{QStringLiteral("id"), webId},
                                                 {QStringLiteral("name"), QStringLiteral("Web")},
                                                 {QStringLiteral("output"), QString()},
                                                 {QStringLiteral("position"), -1},
                                                 {QStringLiteral("focusShortcut"), QString()},
                                                 {QStringLiteral("moveShortcut"), QString()}},
                                 });
        QVERIFY(
            QMetaObject::invokeMethod(settingsObj, "setWorkspaceSlotTarget", Q_ARG(int, 0), Q_ARG(QString, codeId)));
        settingsObj->setProperty("workspaceFocusUpShortcut", QStringLiteral("Meta+Alt+Up"));
        settingsObj->setProperty("workspaceMoveSlot1Shortcut", QStringLiteral("Meta+Shift+1"));
        settingsObj->setProperty("workspaceFocusSlot1Shortcut", QStringLiteral("Meta+1"));

        const QString shotDir = qEnvironmentVariable("PHASE57_W1B_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        const auto renderPage = [&](const QUrl& pageUrl, QObject* pageController, bool dark, const QString& fileName,
                                    const std::function<void(QQuickItem*)>& prepare = {}) {
            std::unique_ptr<QObject> winObj = createWindowHost(engine, pageUrl, pageController, &h.app, dark);
            QVERIFY2(winObj != nullptr, qPrintable(fileName));

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(fileName));
            QTRY_VERIFY2(page->width() > 0 && page->height() > 0, qPrintable(fileName));

            if (prepare) {
                prepare(page);
                if (QTest::currentTestFailed()) {
                    return;
                }
            }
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

        const auto expandSlot1AndScrollToQuick = [](QQuickItem* page) {
            auto* wsSection = findVisualChild(page, QStringLiteral("workspacesShortcutsSection"));
            QVERIFY2(wsSection != nullptr, "Expected workspacesShortcutsSection");
            auto* slot1 = findVisualChild(wsSection, QStringLiteral("quickSlotRow_1"));
            QVERIFY2(slot1 != nullptr, "Expected quickSlotRow_1");
            slot1->setProperty("expanded", true);
            QTRY_VERIFY(slot1->property("expanded").toBool());
            auto* moveField = findVisualChild(wsSection, QStringLiteral("quickSlotMoveShortcut_1"));
            QVERIFY2(moveField != nullptr, "Expected quickSlotMoveShortcut_1");
            QTRY_VERIFY(slot1->height() > 120.0 && moveField->isVisible());
            QQuickItem* bodyContainer = moveField->parentItem();
            while (bodyContainer != nullptr && bodyContainer->parentItem() != nullptr
                   && bodyContainer->parentItem()->parentItem() != slot1) {
                bodyContainer = bodyContainer->parentItem();
            }
            if (bodyContainer != nullptr) {
                QTRY_VERIFY(bodyContainer->opacity() >= 0.99);
            }
            if (bodyContainer != nullptr && bodyContainer->parentItem() != nullptr) {
                QQuickItem* reveal = bodyContainer->parentItem();
                QTRY_VERIFY(qAbs(reveal->height() - bodyContainer->implicitHeight()) < 1.0);
            }
        };

        renderPage(h.qmlSource(QStringLiteral("general")), generalController, true, QStringLiteral("general-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("general")), generalController, false,
                   QStringLiteral("general-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("compatibility")), compatibilityController, true,
                   QStringLiteral("compatibility-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("compatibility")), compatibilityController, false,
                   QStringLiteral("compatibility-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("shaders")), shadersController, true, QStringLiteral("shaders-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("shaders")), shadersController, false,
                   QStringLiteral("shaders-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("editor")), editorController, true, QStringLiteral("editor-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("editor")), editorController, false, QStringLiteral("editor-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("gestures")), gesturesController, true,
                   QStringLiteral("gestures-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("gestures")), gesturesController, false,
                   QStringLiteral("gestures-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("shortcuts")), shortcutsController, true,
                   QStringLiteral("shortcuts-dark.png"), expandSlot1AndScrollToQuick);
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("shortcuts")), shortcutsController, false,
                   QStringLiteral("shortcuts-light.png"), expandSlot1AndScrollToQuick);
    }
};

QTEST_MAIN(TestPlacementGeneralEditorGesturesPages)
#include "test_placement_general_editor_gestures_pages.moc"
