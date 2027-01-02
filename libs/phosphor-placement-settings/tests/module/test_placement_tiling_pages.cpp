// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3c ported tiling pages of `placement.so`
// (Phosphor.Design + Phosphor.Settings + Phosphor.Style, zero Kirigami, zero
// QtQuick.Controls, zero Phosphor.Components):
//   * Static source purity across 100% of qml/pages/tiling/ (all 10 files)
//     plus consolidated PriorityPage.qml and ShortcutsPage.qml
//   * TilingSimplePage: all 17 manifest search anchors, algorithm selection +
//     live preview, split ratio slider, focused max-windows SpinBox reset,
//     shared Window Handling and Focus sections
//   * TilingAlgorithmPage: all 6 manifest search anchors, per-screen scope and
//     overrides, master ratio / ratio step sliders, focused master-count and
//     max-windows SpinBox resets, dynamic custom script parameters (cluster)
//   * TilingBehaviorPage: all 18 manifest search anchors, Always re-insert +
//     TriggerList max-slots inversion, toggle mode, focused grace SpinBox reset,
//     shared Window Handling and Focus sections
//   * ShortcutsPage (tiling quick shortcuts): tilingQuickShortcuts anchor,
//     9 algorithm slots assign/clear
//   * NewAlgorithmDialog: modal T.Popup + DialogCard open, template selection,
//     validation / inline error, single-submit Return guard, close focus restore
//   * Offscreen software rendering of dark + light screenshots for
//     TilingSimplePage, TilingAlgorithmPage, and TilingBehaviorPage
//     (exported via PHASE57_W3C_SHOT_DIR)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/TilingPagesHostWindow.qml")));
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

// Deterministic test double for LayoutLibrary so NewAlgorithmDialog creation,
// inline error handling, and single-submit guards can be tested without writing
// files or launching an external text editor.
class FakeAlgorithmLibrary : public QObject
{
    Q_OBJECT

public:
    explicit FakeAlgorithmLibrary(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    bool failNext = false;
    QString failMessage = QStringLiteral("Algorithm name already exists.");
    int createCalls = 0;
    int openCalls = 0;
    QString lastCreatedName;
    QString lastBaseTemplate;
    QVariantMap lastCapabilities;

    Q_INVOKABLE QString createAlgorithm(const QString& name, const QString& baseTemplate,
                                        const QVariantMap& capabilities)
    {
        ++createCalls;
        lastCreatedName = name;
        lastBaseTemplate = baseTemplate;
        lastCapabilities = capabilities;
        if (failNext) {
            failNext = false;
            Q_EMIT algorithmOperationFailed(failMessage);
            return {};
        }
        return QStringLiteral("my-custom-algo");
    }

    Q_INVOKABLE void openAlgorithm(const QString& /*algorithmId*/)
    {
        ++openCalls;
    }

Q_SIGNALS:
    void algorithmOperationFailed(const QString& reason);
};

class TestPlacementTilingPages : public QObject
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

    static int findComboIndexContaining(QQuickItem* combo, const QString& needle)
    {
        if (combo == nullptr) {
            return -1;
        }
        const QVariantList model = combo->property("model").toList();
        for (int i = 0; i < model.size(); ++i) {
            if (model.at(i).toMap().value(QStringLiteral("text")).toString().contains(needle, Qt::CaseInsensitive)) {
                return i;
            }
        }
        return -1;
    }

    std::unique_ptr<QTemporaryDir> m_xdgDataDir;
    bool m_hadXdgDataDirs = false;
    QByteArray m_savedXdgDataDirs;

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));

        // Expose bundled data/algorithms (and data/layouts) via XDG_DATA_DIRS
        // so ScriptedAlgorithmLoader loads real bundled Luau algorithms inside
        // the isolated test sandbox.
        m_xdgDataDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_xdgDataDir->isValid());
        const QString dataRoot = m_xdgDataDir->path();
        const QString suiteDir = dataRoot + QStringLiteral("/phosphor-works");
        QVERIFY(QDir().mkpath(suiteDir));

        for (const auto& pair : {QPair<QString, QString>{QStringLiteral("algorithms"), QStringLiteral("*.luau")},
                                 QPair<QString, QString>{QStringLiteral("layouts"), QStringLiteral("*.json")}}) {
            const QString srcDir = QStringLiteral(P_ENGINE_DATA_DIR) + QLatin1Char('/') + pair.first;
            const QString dstDir = suiteDir + QLatin1Char('/') + pair.first;
            if (QDir(srcDir).exists()) {
                QVERIFY(QDir().mkpath(dstDir));
                QDirIterator it(srcDir, {pair.second}, QDir::Files);
                while (it.hasNext()) {
                    const QString file = it.next();
                    QVERIFY(QFile::copy(file, dstDir + QLatin1Char('/') + QFileInfo(file).fileName()));
                }
            }
        }

        m_hadXdgDataDirs = qEnvironmentVariableIsSet("XDG_DATA_DIRS");
        m_savedXdgDataDirs = qgetenv("XDG_DATA_DIRS");
        QByteArray updated = dataRoot.toUtf8();
        if (!m_savedXdgDataDirs.isEmpty()) {
            updated.append(':');
            updated.append(m_savedXdgDataDirs);
        }
        qputenv("XDG_DATA_DIRS", updated);
    }

    void cleanupTestCase()
    {
        if (m_hadXdgDataDirs) {
            qputenv("XDG_DATA_DIRS", m_savedXdgDataDirs);
        } else {
            qunsetenv("XDG_DATA_DIRS");
        }
        m_xdgDataDir.reset();
    }

    void init()
    {
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop")));
    }

    void qmlSources_allTilingDirFilesArePure()
    {
        const QDir tilingDir(QStringLiteral(P_MODULE_QML_DIR "/pages/tiling"));
        const QStringList qmlFiles = tilingDir.entryList({QStringLiteral("*.qml")}, QDir::Files, QDir::Name);
        QVERIFY2(qmlFiles.size() >= 10, qPrintable(QString::number(qmlFiles.size())));

        const QStringList requiredFiles{
            QStringLiteral("AlgorithmPreview.qml"),    QStringLiteral("AlgorithmPreviewCard.qml"),
            QStringLiteral("ChainEditor.qml"),         QStringLiteral("NewAlgorithmDialog.qml"),
            QStringLiteral("TilingAlgorithmPage.qml"), QStringLiteral("TilingBehaviorPage.qml"),
            QStringLiteral("TilingFocusCard.qml"),     QStringLiteral("TilingLibraryPage.qml"),
            QStringLiteral("TilingSimplePage.qml"),    QStringLiteral("TilingWindowHandlingCard.qml"),
        };
        for (const QString& req : requiredFiles) {
            QVERIFY2(qmlFiles.contains(req), qPrintable(req));
        }

        QStringList relFiles;
        for (const QString& name : qmlFiles) {
            relFiles << QStringLiteral("qml/pages/tiling/") + name;
        }
        relFiles << QStringLiteral("qml/pages/priority/PriorityPage.qml")
                 << QStringLiteral("qml/pages/shortcuts/ShortcutsPage.qml");

        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : std::as_const(relFiles)) {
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

    void tilingSimplePage_anchorsTuningFocusedSpinResetAndSharedCards()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("tiling-simple")));
        QVERIFY(ctrl != nullptr);

        QObject* tuningPart = partOf(h, QStringLiteral("tiling-simple"), "tuning");
        QVERIFY(tuningPart != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("tiling-simple")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("tilingSimple"),
            QStringLiteral("simpleAlgorithm"),
            QStringLiteral("simpleMasterRatio"),
            QStringLiteral("simpleMaxWindows"),
            QStringLiteral("windowHandling"),
            QStringLiteral("newWindowPlacement"),
            QStringLiteral("respectMinimumSize"),
            QStringLiteral("smartGaps"),
            QStringLiteral("restoreUntiledWindowsPosition"),
            QStringLiteral("keepFloatingAbove"),
            QStringLiteral("stickyWindows"),
            QStringLiteral("dragBehavior"),
            QStringLiteral("overflowBehavior"),
            QStringLiteral("overflowFollowWindow"),
            QStringLiteral("focus"),
            QStringLiteral("focusNewWindows"),
            QStringLiteral("focusFollowsMouse"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Select Master + Stack algorithm via combo and verify preview zones populate.
        QVERIFY(ctrl->values() != nullptr);
        QQuickItem* algoCombo = findVisualChild(page, QStringLiteral("algorithmCombo"));
        QQuickItem* preview = findVisualChild(page, QStringLiteral("algorithmPreview"));
        QVERIFY(algoCombo != nullptr);
        QVERIFY(preview != nullptr);
        QTRY_VERIFY(algoCombo->property("count").toInt() > 0);

        const int masterIdx = findComboIndexContaining(algoCombo, QStringLiteral("Master"));
        QVERIFY2(masterIdx >= 0, "Expected Master + Stack algorithm in picker");
        QVERIFY(QMetaObject::invokeMethod(algoCombo, "activated", Q_ARG(int, masterIdx)));
        QTRY_VERIFY(!ctrl->values()->property("defaultAlgorithm").toString().isEmpty());
        QTRY_VERIFY(!preview->property("zones").toList().isEmpty());

        // Adjust master ratio slider and verify per-algorithm tuning updates.
        QQuickItem* ratioSlider = findVisualChild(page, QStringLiteral("simpleMasterRatioSlider"));
        QVERIFY(ratioSlider != nullptr);
        QTRY_VERIFY(ratioSlider->isVisible());
        ratioSlider->setProperty("value", 70);
        QVERIFY(QMetaObject::invokeMethod(ratioSlider, "moved"));
        const QString activeAlgo = ctrl->values()->property("defaultAlgorithm").toString();
        QVariantMap algoMap;
        QVERIFY(QMetaObject::invokeMethod(tuningPart, "algorithmSettingsFor", Q_RETURN_ARG(QVariantMap, algoMap),
                                          Q_ARG(QString, activeAlgo)));
        QVERIFY(qAbs(algoMap.value(QStringLiteral("splitRatio")).toDouble() - 0.70) < 0.01);

        // Focused max-windows SpinBox reset restores default value and clears focus cleanly.
        QQuickItem* maxWinRow = findVisualChild(page, QStringLiteral("row_simpleMaxWindows"));
        QQuickItem* maxWinSpin = findVisualChild(page, QStringLiteral("simpleMaxWindowsSpinBox"));
        QVERIFY(maxWinRow != nullptr);
        QVERIFY(maxWinSpin != nullptr);
        const int origMax = maxWinSpin->property("value").toInt();
        const int targetMax = (origMax == 9) ? 7 : 9;
        maxWinSpin->forceActiveFocus();
        QTRY_VERIFY(maxWinSpin->hasActiveFocus());
        maxWinSpin->setProperty("value", targetMax);
        QVERIFY(QMetaObject::invokeMethod(maxWinSpin, "valueModified"));
        QTRY_COMPARE(maxWinRow->property("modified").toBool(), true);

        QVERIFY(QMetaObject::invokeMethod(maxWinRow, "reset"));
        QTRY_COMPARE(maxWinSpin->property("value").toInt(), origMax);
        QTRY_VERIFY(!maxWinSpin->hasActiveFocus());

        // Shared Window Handling + Focus sections work.
        QQuickItem* smartGapsSwitch = findVisualChild(page, QStringLiteral("smartGapsSwitch"));
        QQuickItem* overflowCombo = findVisualChild(page, QStringLiteral("overflowBehaviorCombo"));
        QQuickItem* overflowFollowRow = findVisualChild(page, QStringLiteral("row_overflowFollowWindow"));
        QQuickItem* focusNewSwitch = findVisualChild(page, QStringLiteral("focusNewWindowsSwitch"));
        QVERIFY(smartGapsSwitch != nullptr);
        QVERIFY(overflowCombo != nullptr);
        QVERIFY(overflowFollowRow != nullptr);
        QVERIFY(focusNewSwitch != nullptr);

        const bool origSmartGaps = ctrl->values()->property("smartGaps").toBool();
        smartGapsSwitch->setProperty("checked", !origSmartGaps);
        QVERIFY(QMetaObject::invokeMethod(smartGapsSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("smartGaps").toBool(), !origSmartGaps);

        QVERIFY(QMetaObject::invokeMethod(overflowCombo, "activated", Q_ARG(int, 3)));
        QTRY_COMPARE(ctrl->values()->property("overflowBehavior").toInt(), 3);
        QTRY_VERIFY(overflowFollowRow->isEnabled());

        const bool origFocusNew = ctrl->values()->property("focusNewWindows").toBool();
        focusNewSwitch->setProperty("checked", !origFocusNew);
        QVERIFY(QMetaObject::invokeMethod(focusNewSwitch, "toggled"));
        QTRY_COMPARE(ctrl->values()->property("focusNewWindows").toBool(), !origFocusNew);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void tilingAlgorithmPage_anchorsTuningCustomParamsAndPerScreenOverrides()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("tiling-algorithm")));
        QVERIFY(ctrl != nullptr);

        QObject* scopePart = partOf(h, QStringLiteral("tiling-algorithm"), "scope");
        QObject* overridesPart = partOf(h, QStringLiteral("tiling-algorithm"), "overrides");
        QObject* tuningPart = partOf(h, QStringLiteral("tiling-algorithm"), "tuning");
        QVERIFY(scopePart != nullptr);
        QVERIFY(overridesPart != nullptr);
        QVERIFY(tuningPart != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("tiling-algorithm")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("algorithm"),   QStringLiteral("maxWindows"),    QStringLiteral("singleWindowShape"),
            QStringLiteral("masterRatio"), QStringLiteral("ratioStepSize"), QStringLiteral("masterCount"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Select Master + Stack so masterRatio and masterCount are both active.
        QVERIFY(ctrl->values() != nullptr);
        ctrl->values()->setProperty("defaultAlgorithm", QStringLiteral("master-stack"));
        QQuickItem* masterRatioSlider = findVisualChild(page, QStringLiteral("masterRatioSlider"));
        QQuickItem* masterCountRow = findVisualChild(page, QStringLiteral("row_masterCount"));
        QQuickItem* masterCountSpin = findVisualChild(page, QStringLiteral("masterCountSpinBox"));
        QQuickItem* maxWinSpin = findVisualChild(page, QStringLiteral("maxWindowsSpinBox"));
        QVERIFY(masterRatioSlider != nullptr);
        QVERIFY(masterCountRow != nullptr);
        QVERIFY(masterCountSpin != nullptr);
        QVERIFY(maxWinSpin != nullptr);
        QTRY_VERIFY(masterRatioSlider->isVisible());
        QTRY_VERIFY(masterCountSpin->isVisible());

        // Split ratio slider updates per-algorithm tuning.
        masterRatioSlider->setProperty("value", 65);
        QVERIFY(QMetaObject::invokeMethod(masterRatioSlider, "moved"));
        QVariantMap msMap;
        QVERIFY(QMetaObject::invokeMethod(tuningPart, "algorithmSettingsFor", Q_RETURN_ARG(QVariantMap, msMap),
                                          Q_ARG(QString, QStringLiteral("master-stack"))));
        QVERIFY(qAbs(msMap.value(QStringLiteral("splitRatio")).toDouble() - 0.65) < 0.01);

        // Focused masterCount SpinBox edit + reset restores default & clears focus.
        const int origMasterCount = masterCountSpin->property("value").toInt();
        masterCountSpin->forceActiveFocus();
        QTRY_VERIFY(masterCountSpin->hasActiveFocus());
        masterCountSpin->setProperty("value", origMasterCount + 1);
        QVERIFY(QMetaObject::invokeMethod(masterCountSpin, "valueModified"));
        QTRY_COMPARE(masterCountRow->property("modified").toBool(), true);

        QVERIFY(QMetaObject::invokeMethod(masterCountRow, "reset"));
        QTRY_COMPARE(masterCountSpin->property("value").toInt(), origMasterCount);
        QTRY_VERIFY(!masterCountSpin->hasActiveFocus());

        // Switch to "cluster" which declares custom script parameters.
        ctrl->values()->setProperty("defaultAlgorithm", QStringLiteral("cluster"));
        QQuickItem* customSection = findVisualChild(page, QStringLiteral("sectionCustomParams"));
        QVERIFY(customSection != nullptr);
        QTRY_VERIFY(customSection->isVisible());

        QVariantList customDefs;
        QVERIFY(QMetaObject::invokeMethod(tuningPart, "customParamsForAlgorithm",
                                          Q_RETURN_ARG(QVariantList, customDefs),
                                          Q_ARG(QString, QStringLiteral("cluster"))));
        QVERIFY(!customDefs.isEmpty());
        const QVariantMap firstDef = customDefs.first().toMap();
        const QString paramName = firstDef.value(QStringLiteral("name")).toString();
        QVERIFY(!paramName.isEmpty());
        QQuickItem* paramRow = nullptr;
        QTRY_VERIFY2((paramRow = findVisualChild(page, QStringLiteral("rowCustomParam_") + paramName)) != nullptr,
                     qPrintable(paramName));

        // Per-screen override isolates screen edits from global per-algorithm slot.
        const QString screen = QStringLiteral("DP-1");
        scopePart->setProperty("scopeScreenName", screen);
        const int beforeGlobalMax = maxWinSpin->property("value").toInt();
        const int perScreenMax = (beforeGlobalMax == 6) ? 8 : 6;
        maxWinSpin->setProperty("value", perScreenMax);
        QVERIFY(QMetaObject::invokeMethod(maxWinSpin, "valueModified"));

        bool hasOv = false;
        QVERIFY(QMetaObject::invokeMethod(overridesPart, "hasOverrides", Q_RETURN_ARG(bool, hasOv),
                                          Q_ARG(QString, screen), Q_ARG(QString, QStringLiteral("algorithm"))));
        QVERIFY(hasOv);

        QVERIFY(QMetaObject::invokeMethod(overridesPart, "clearOverrides", Q_ARG(QString, screen),
                                          Q_ARG(QString, QStringLiteral("algorithm"))));
        scopePart->setProperty("scopeScreenName", QString());
        QTRY_COMPARE(maxWinSpin->property("value").toInt(), beforeGlobalMax);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void tilingBehaviorPage_anchorsTriggersFocusedGraceResetAndSharedCards()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("tiling-behavior")));
        QVERIFY(ctrl != nullptr);

        QObject* triggersPart = partOf(h, QStringLiteral("tiling-behavior"), "triggers");
        QVERIFY(triggersPart != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("tiling-behavior")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QTRY_VERIFY(page->width() > 0 && page->height() > 0);

        const QStringList expectedAnchors{
            QStringLiteral("triggers"),
            QStringLiteral("alwaysReinsertOnDrag"),
            QStringLiteral("holdToReinsert"),
            QStringLiteral("triggersToggleMode"),
            QStringLiteral("releaseGracePeriod"),
            QStringLiteral("windowHandling"),
            QStringLiteral("newWindowPlacement"),
            QStringLiteral("respectMinimumSize"),
            QStringLiteral("smartGaps"),
            QStringLiteral("restoreUntiledWindowsPosition"),
            QStringLiteral("keepFloatingAbove"),
            QStringLiteral("stickyWindows"),
            QStringLiteral("dragBehavior"),
            QStringLiteral("overflowBehavior"),
            QStringLiteral("overflowFollowWindow"),
            QStringLiteral("focus"),
            QStringLiteral("focusNewWindows"),
            QStringLiteral("focusFollowsMouse"),
        };
        verifyAnchorsReveal(page, expectedAnchors);
        if (QTest::currentTestFailed()) {
            return;
        }

        // Always re-insert switch flips trigger list max slots from 4 to 3.
        QQuickItem* alwaysSwitch = findVisualChild(page, QStringLiteral("alwaysReinsertOnDragSwitch"));
        QQuickItem* triggerList = findVisualChild(page, QStringLiteral("reinsertTriggerList"));
        QVERIFY(alwaysSwitch != nullptr);
        QVERIFY(triggerList != nullptr);
        QCOMPARE(triggerList->property("maximum").toInt(), 4);

        alwaysSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(alwaysSwitch, "toggled"));
        QTRY_COMPARE(triggersPart->property("alwaysReinsertIntoStack").toBool(), true);
        QTRY_COMPARE(triggerList->property("maximum").toInt(), 3);

        // Toggle mode disables release grace period row.
        QQuickItem* toggleSwitch = findVisualChild(page, QStringLiteral("triggersToggleModeSwitch"));
        QQuickItem* graceRow = findVisualChild(page, QStringLiteral("row_releaseGracePeriod"));
        QQuickItem* graceSpin = findVisualChild(page, QStringLiteral("releaseGracePeriodSpin"));
        QVERIFY(toggleSwitch != nullptr);
        QVERIFY(graceRow != nullptr);
        QVERIFY(graceSpin != nullptr);

        toggleSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(toggleSwitch, "toggled"));
        QTRY_VERIFY(!graceRow->isEnabled());

        toggleSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(toggleSwitch, "toggled"));
        QTRY_VERIFY(graceRow->isEnabled());

        // Focused grace SpinBox reset restores default value and clears focus.
        QVERIFY(ctrl->values() != nullptr);
        const int origGrace = ctrl->values()->property("releaseGracePeriod").toInt();
        const int editedGrace = origGrace + 150;
        graceSpin->forceActiveFocus();
        QTRY_VERIFY(graceSpin->hasActiveFocus());
        graceSpin->setProperty("value", editedGrace);
        QVERIFY(QMetaObject::invokeMethod(graceSpin, "valueModified"));
        QTRY_COMPARE(ctrl->values()->property("releaseGracePeriod").toInt(), editedGrace);

        QVERIFY(QMetaObject::invokeMethod(graceRow, "reset"));
        QTRY_COMPARE(ctrl->values()->property("releaseGracePeriod").toInt(), origGrace);
        QTRY_COMPARE(graceSpin->property("value").toInt(), origGrace);
        QTRY_VERIFY(!graceSpin->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void tilingQuickShortcutsPage_anchorsAssignAndClearSlot()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl = qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("shortcuts")));
        QVERIFY(ctrl != nullptr);

        QObject* quickSlots = partOf(h, QStringLiteral("shortcuts"), "tilingSlots");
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

        verifyAnchorsReveal(page, {QStringLiteral("tilingQuickShortcuts")});
        if (QTest::currentTestFailed()) {
            return;
        }

        QQuickItem* card = findVisualChild(page, QStringLiteral("tilingQuickLayoutSlotsCard"));
        QVERIFY(card != nullptr);

        // All 9 rows exist; assign an algorithm to slot 1 and then clear it.
        for (int slot = 1; slot <= 9; ++slot) {
            QVERIFY2(findVisualChild(card, QStringLiteral("quickSlotRow_%1").arg(slot)) != nullptr,
                     qPrintable(QString::number(slot)));
        }

        QQuickItem* slot1Combo = findVisualChild(card, QStringLiteral("quickSlotCombo_1"));
        QQuickItem* slot1Clear = findVisualChild(card, QStringLiteral("quickSlotClearButton_1"));
        QVERIFY(slot1Combo != nullptr);
        QVERIFY(slot1Clear != nullptr);
        QTRY_VERIFY(slot1Combo->property("count").toInt() > 1);

        QVERIFY(QMetaObject::invokeMethod(slot1Combo, "activated", Q_ARG(int, 1)));
        QString assigned;
        QVERIFY(QMetaObject::invokeMethod(quickSlots, "layoutId", Q_RETURN_ARG(QString, assigned), Q_ARG(int, 1)));
        QVERIFY2(assigned.startsWith(QLatin1String("autotile:")), qPrintable(assigned));
        QTRY_VERIFY(slot1Clear->isEnabled());

        QVERIFY(QMetaObject::invokeMethod(slot1Clear, "clicked"));
        QString cleared;
        QVERIFY(QMetaObject::invokeMethod(quickSlots, "layoutId", Q_RETURN_ARG(QString, cleared), Q_ARG(int, 1)));
        QVERIFY(cleared.isEmpty());
        QTRY_VERIFY(!slot1Clear->isEnabled());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void newAlgorithmDialog_modalOpenValidateSingleSubmitAndFocusRestore()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* algorithmsPart = partOf(h, QStringLiteral("tiling-algorithm"), "algorithms");
        QVERIFY(algorithmsPart != nullptr);

        FakeAlgorithmLibrary fakeLib;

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
                property var libraryObj
                property var algorithmsObj
                property alias launcher: launcherBtn
                property alias dialog: newAlgoDlg

                width: 900
                height: 760
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                Style.Button {
                    id: launcherBtn
                    objectName: "launcherBtn"
                    x: 24
                    y: 24
                    text: "New Algorithm"
                    onClicked: newAlgoDlg.open()
                }

                NewAlgorithmDialog {
                    id: newAlgoDlg
                    library: win.libraryObj
                    algorithms: win.algorithmsObj
                }
            }
        )");
        hostComp.setData(qml, QUrl(QStringLiteral("qrc:/test/NewAlgorithmDialogHost.qml")));
        QVERIFY2(hostComp.isReady(), qPrintable(hostComp.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("libraryObj"), QVariant::fromValue<QObject*>(&fakeLib));
        initProps.insert(QStringLiteral("algorithmsObj"), QVariant::fromValue(algorithmsPart));

        std::unique_ptr<QObject> winObj(hostComp.createWithInitialProperties(initProps));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* launcher = winObj->property("launcher").value<QQuickItem*>();
        auto* dialog = winObj->property("dialog").value<QQuickItem*>();
        QVERIFY(launcher != nullptr);
        QVERIFY(dialog != nullptr);

        // Focus launcher, open modal wizard, advance to step 2.
        launcher->forceActiveFocus();
        QTRY_VERIFY(launcher->hasActiveFocus());

        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_COMPARE(dialog->property("opened").toBool(), true);
        QCOMPARE(dialog->property("currentStep").toInt(), 0);

        // Select Master + Stack template, then advance to step 2.
        QObject* popupObj = dialog->findChild<QObject*>(QStringLiteral("newAlgorithmPopup"));
        QVERIFY(popupObj != nullptr);
        auto* dialogCard = qobject_cast<QQuickItem*>(popupObj->property("contentItem").value<QObject*>());
        QVERIFY(dialogCard != nullptr);
        QQuickItem* masterCard = findVisualChild(dialogCard, QStringLiteral("templateCard_master-stack"));
        QVERIFY(masterCard != nullptr);
        dialog->setProperty("baseTemplate", QStringLiteral("master-stack"));
        dialog->setProperty("currentStep", 1);

        QQuickItem* nameField = findVisualChild(dialogCard, QStringLiteral("newAlgorithmNameField"));
        QVERIFY(nameField != nullptr);
        QTRY_VERIFY(nameField->hasActiveFocus());

        // Empty name keeps accept disabled.
        nameField->setProperty("text", QStringLiteral("   "));
        QCOMPARE(dialogCard->property("acceptEnabled").toBool(), false);

        // Failed create displays inline error and keeps modal open for retry.
        fakeLib.failNext = true;
        nameField->setProperty("text", QStringLiteral("My Tiling"));
        QCOMPARE(dialogCard->property("acceptEnabled").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QCOMPARE(fakeLib.createCalls, 1);
        QCOMPARE(dialog->property("opened").toBool(), true);
        QCOMPARE(dialog->property("errorText").toString(), fakeLib.failMessage);

        // Clicking Back clears errorText and restores keyboard focus to dialogCard on step 0.
        QVERIFY(QMetaObject::invokeMethod(dialogCard, "extraClicked"));
        QTRY_COMPARE(dialog->property("currentStep").toInt(), 0);
        QCOMPARE(dialog->property("errorText").toString(), QString());
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        QVERIFY(!dialogCard->property("visualFocus").toBool());

        // A button "Back" that shows the focus hands the ring on to the card.
        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QTRY_VERIFY(nameField->hasActiveFocus());
        const auto backButton = [](this const auto& self, QQuickItem* top) -> QQuickItem* {
            for (QQuickItem* child : top->childItems()) {
                if (child->isVisible() && child->property("flat").isValid()
                    && child->property("text").toString() == QLatin1String("Back")) {
                    return child;
                }
                if (QQuickItem* found = self(child)) {
                    return found;
                }
            }
            return nullptr;
        };
        QQuickItem* back = backButton(dialogCard);
        QVERIFY(back != nullptr);
        back->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        QVERIFY(dialogCard->property("visualFocus").toBool());

        // Advance back to step 2 and submit via Key_Return on nameField.
        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QTRY_COMPARE(dialog->property("currentStep").toInt(), 1);
        QTRY_VERIFY(nameField->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(fakeLib.createCalls, 2);
        QCOMPARE(fakeLib.openCalls, 1);
        QCOMPARE(fakeLib.lastCreatedName, QStringLiteral("My Tiling"));
        QCOMPARE(fakeLib.lastBaseTemplate, QStringLiteral("master-stack"));
        QTRY_COMPARE(dialog->property("opened").toBool(), false);
        QTRY_VERIFY(launcher->hasActiveFocus());

        // A stray accepted() while closed must be a no-op (single-submit guard).
        QVERIFY(QMetaObject::invokeMethod(dialogCard, "accepted"));
        QCOMPARE(fakeLib.createCalls, 2);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* simpleCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("tiling-simple")));
        auto* algoCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("tiling-algorithm")));
        auto* behaviorCtrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("tiling-behavior")));
        QVERIFY(simpleCtrl != nullptr);
        QVERIFY(algoCtrl != nullptr);
        QVERIFY(behaviorCtrl != nullptr);

        // Seed realistic active algorithm so preview + tuning rows render richly.
        QVERIFY(algoCtrl->values() != nullptr);
        algoCtrl->values()->setProperty("defaultAlgorithm", QStringLiteral("master-stack"));

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString shotDir = qEnvironmentVariable("PHASE57_W3C_SHOT_DIR");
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

            // If this page contains an AlgorithmPreview, wait for its zones to populate.
            if (QQuickItem* preview = findVisualChild(page, QStringLiteral("algorithmPreview"))) {
                QTRY_VERIFY2(!preview->property("zones").toList().isEmpty(), qPrintable(fileName));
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

        renderPage(h.qmlSource(QStringLiteral("tiling-simple")), simpleCtrl, true,
                   QStringLiteral("tiling-simple-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("tiling-simple")), simpleCtrl, false,
                   QStringLiteral("tiling-simple-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("tiling-algorithm")), algoCtrl, true,
                   QStringLiteral("tiling-algorithm-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("tiling-algorithm")), algoCtrl, false,
                   QStringLiteral("tiling-algorithm-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        renderPage(h.qmlSource(QStringLiteral("tiling-behavior")), behaviorCtrl, true,
                   QStringLiteral("tiling-behavior-dark.png"));
        if (QTest::currentTestFailed()) {
            return;
        }
        renderPage(h.qmlSource(QStringLiteral("tiling-behavior")), behaviorCtrl, false,
                   QStringLiteral("tiling-behavior-light.png"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementTilingPages)
#include "test_placement_tiling_pages.moc"
