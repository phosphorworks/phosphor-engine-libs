// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3f-2 ported animation event cards and
// chips of `placement.so` (Phosphor.Design + Phosphor.Settings +
// Phosphor.Style, zero Kirigami, zero QtQuick.Controls, zero
// Phosphor.Components, zero PhosphorMotionAnimation across the entire
// qml/pages/animations/ directory):
//   * Static purity across ALL .qml files under qml/pages/animations/
//   * InertAnimationEventChip and StockAnimationConflictChip predicates,
//     suppression updates, keyboard focus, and Style.ToolTip lifecycle
//   * AnimationEventCardBanners: inheritance info, isolation root copy,
//     shadowing-children warning + remediation signal, stale-params info +
//     remediation signal, mirror-divergence warning, and italic Current line
//   * AnimationEventCard: collapse/expand, direct per-field duration/curve
//     writes and reverts, shader pack selection + PackEditorBody, reset button
//   * AnimationEventCardColumn, AnimationEventCardList,
//     AnimationsTransitionsPage (5 tabs), AnimationsMotionPage (6 tabs),
//     and AnimationsSimplePage (GlobalTimingDefaultsCard + mirror divergence)
//   * Teardown with no invalid-context anchor warnings
//   * Offscreen software renders (dark + light, exported via PHOSPHOR_RENDER_DIR):
//     animations-transitions-{dark,light}.png,
//     animations-simple-{dark,light}.png (plus dark-surface purity check),
//     animations-event-card-expanded-{dark,light}.png

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include <QColor>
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
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

bool copyDirectoryRecursive(const QString& srcDir, const QString& dstDir)
{
    QDir src(srcDir);
    if (!src.exists()) {
        return false;
    }
    if (!QDir().mkpath(dstDir)) {
        return false;
    }
    QDirIterator it(srcDir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString srcPath = it.next();
        const QString rel = src.relativeFilePath(srcPath);
        const QString dstPath = dstDir + QLatin1Char('/') + rel;
        if (it.fileInfo().isDir()) {
            if (!QDir().mkpath(dstPath)) {
                return false;
            }
        } else {
            QDir().mkpath(QFileInfo(dstPath).absolutePath());
            QFile::remove(dstPath);
            if (!QFile::copy(srcPath, dstPath)) {
                return false;
            }
        }
    }
    return true;
}

void seedBundledAnimationPacksIntoUserData()
{
    const QString packsSrc = QStringLiteral(PHOSPHOR_ANIMATION_PACKS_DIR);
    const QString dataBase = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString userPacksDir =
        QDir::cleanPath(dataBase + PhosphorEngineRuntime::ConfigDefaults::userAnimationsSubdir());
    QDir().mkpath(userPacksDir);
    for (const QString& packName :
         {QStringLiteral("shared"), QStringLiteral("apparition"), QStringLiteral("aura-glow")}) {
        const QString src = packsSrc + QLatin1Char('/') + packName;
        const QString dst = userPacksDir + QLatin1Char('/') + packName;
        if (QDir(src).exists()) {
            copyDirectoryRecursive(src, dst);
        }
    }
}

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

double brightPixelRatio(const QImage& image)
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        return 1.0;
    }
    const QImage rgba = image.convertToFormat(QImage::Format_ARGB32);
    int bright = 0;
    int total = 0;
    for (int y = 0; y < rgba.height(); y += 4) {
        for (int x = 0; x < rgba.width(); x += 4) {
            const QColor c(rgba.pixel(x, y));
            if (c.red() > 215 && c.green() > 215 && c.blue() > 215) {
                ++bright;
            }
            ++total;
        }
    }
    return total > 0 ? static_cast<double>(bright) / static_cast<double>(total) : 1.0;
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

QObject* partOf(const ModuleHarness& h, const QString& pageId, const char* name)
{
    return h.parts(pageId).value(QLatin1String(name)).value<QObject*>();
}

std::unique_ptr<QObject> createWindowHost(QQmlEngine& engine, const QUrl& pageSource, QObject* pageController,
                                          QObject* settingsApp, bool darkMode = true, int width = 1040,
                                          int height = 900)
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

            width: 1040
            height: 900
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
                anchors.fill: parent
                Component.onCompleted: {
                    setSource(win.pageSource, {
                        "controller": win.pageController,
                        "settingsApp": win.settingsApp
                    });
                }
            }
        }
    )");
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/EventCardsHostWindow.qml")));
    if (!wrapper.isReady()) {
        qWarning().noquote() << wrapper.errorString();
        return nullptr;
    }

    QVariantMap initProps;
    initProps.insert(QStringLiteral("darkMode"), darkMode);
    initProps.insert(QStringLiteral("pageSource"), pageSource);
    initProps.insert(QStringLiteral("pageController"), QVariant::fromValue(pageController));
    initProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue(settingsApp));
    initProps.insert(QStringLiteral("width"), width);
    initProps.insert(QStringLiteral("height"), height);

    std::unique_ptr<QObject> winObj(wrapper.createWithInitialProperties(initProps));
    if (!winObj) {
        qWarning().noquote() << wrapper.errorString();
    }
    return winObj;
}

} // namespace

class TestPlacementAnimationsEventCards : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_xdgDataTemp;
    QByteArray m_savedXdgDataHome;
    bool m_hadXdgDataHome = false;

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

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY2(m_xdgDataTemp.isValid(), "Failed to create temporary XDG_DATA_HOME directory");
        m_hadXdgDataHome = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        if (m_hadXdgDataHome) {
            m_savedXdgDataHome = qgetenv("XDG_DATA_HOME");
        }
        qputenv("XDG_DATA_HOME", m_xdgDataTemp.path().toUtf8());
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
        seedBundledAnimationPacksIntoUserData();
    }

    void cleanupTestCase()
    {
        if (m_hadXdgDataHome) {
            qputenv("XDG_DATA_HOME", m_savedXdgDataHome);
        } else {
            qunsetenv("XDG_DATA_HOME");
        }
    }

    void init()
    {
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop")));
    }

    void qmlSources_entireAnimationsDirectoryIsPure()
    {
        const QString animationsDir = QStringLiteral(P_MODULE_QML_DIR "/pages/animations");
        QDirIterator it(animationsDir, {QStringLiteral("*.qml")}, QDir::Files, QDirIterator::Subdirectories);
        QStringList files;
        while (it.hasNext()) {
            files.append(QDir(QStringLiteral(P_MODULE_DIR)).relativeFilePath(it.next()));
        }
        files.sort();
        QVERIFY2(
            files.size() >= 24,
            qPrintable(
                QStringLiteral("Expected at least 24 files under qml/pages/animations/, found %1").arg(files.size())));

        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        for (const QString& rel : std::as_const(files)) {
            const QString src = PlacementTest::readModuleFile(rel);
            QVERIFY2(!src.isEmpty(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("org.kde.kirigami")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Kirigami.")), qPrintable(rel));
            QVERIFY2(!controlsRe.match(src).hasMatch(), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("Phosphor.Components")), qPrintable(rel));
            QVERIFY2(!src.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(rel));
        }

        // Strict checks on the ported event card components and tabbed pages.
        const QStringList waveFiles{
            QStringLiteral("qml/pages/animations/InertAnimationEventChip.qml"),
            QStringLiteral("qml/pages/animations/StockAnimationConflictChip.qml"),
            QStringLiteral("qml/pages/animations/AnimationEventCardBanners.qml"),
            QStringLiteral("qml/pages/animations/AnimationEventCard.qml"),
            QStringLiteral("qml/pages/animations/AnimationEventCardColumn.qml"),
            QStringLiteral("qml/pages/animations/AnimationEventCardList.qml"),
            QStringLiteral("qml/pages/animations/AnimationsTransitionsPage.qml"),
            QStringLiteral("qml/pages/animations/AnimationsMotionPage.qml"),
        };
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));
        const QRegularExpression rawColorRe(QStringLiteral(R"re("#[0-9A-Fa-f]{6,8}"|"(?:white|black)")re"));
        for (const QString& rel : waveFiles) {
            const QString src = PlacementTest::readModuleFile(rel);
            const QString stripped = PlacementTest::stripComments(src);
            const auto fnMatch = unannotatedTypedFnRe.match(stripped);
            QVERIFY2(!fnMatch.hasMatch(), qPrintable(rel + QStringLiteral(": ") + fnMatch.captured(0)));
            const auto colorMatch = rawColorRe.match(stripped);
            QVERIFY2(!colorMatch.hasMatch(), qPrintable(rel + QStringLiteral(": ") + colorMatch.captured(0)));
        }
    }

    void chips_inertAndStockConflictBehavior()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* shadersPart = partOf(h, QStringLiteral("animations-transitions"), "shaders");
        QVERIFY(shadersPart != nullptr);

        QVariantList minEffects;
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "availableShaderEffectsForPath",
                                          Q_RETURN_ARG(QVariantList, minEffects),
                                          Q_ARG(QString, QStringLiteral("window.appearance.minimize"))));
        QVERIFY2(!minEffects.isEmpty(), "Expected bundled minimize-compatible animation shader packs");
        const QString firstPackId = minEffects.first().toMap().value(QStringLiteral("id")).toString();
        QVERIFY(!firstPackId.isEmpty());

        const auto cleanup = qScopeGuard([shadersPart]() {
            const QStringList paths{QStringLiteral("window.appearance.minimize"),
                                    QStringLiteral("window.movement.placeIn"),
                                    QStringLiteral("window.movement.placeOut")};
            QMetaObject::invokeMethod(shadersPart, "clearShaderOverrideOnPaths", Q_ARG(QStringList, paths));
        });

        // Explicitly disable tree packs on minimize and both placement legs (engaged-empty
        // sentinel) so stockSuppressedEvents does not suppress them and StockAnimationConflictChip
        // shows for both minimize and maximize rules.
        int written = -1;
        const QStringList conflictPaths{QStringLiteral("window.appearance.minimize"),
                                        QStringLiteral("window.movement.placeIn"),
                                        QStringLiteral("window.movement.placeOut")};
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, conflictPaths), Q_ARG(QString, QString()),
                                          Q_ARG(QVariantMap, QVariantMap{})));
        QVERIFY(written >= 0);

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
                property var ctrl
                property var inertAction: ({ "type": "overrideAnimationShader", "event": "window.appearance.open", "effectId": "pack" })
                property var conflictAction: ({ "type": "overrideAnimationShader", "event": "window.appearance.minimize", "effectId": "pack" })
                property alias inertChip: inertChip
                property alias conflictChip: conflictChip

                width: 600
                height: 300
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                Row {
                    anchors.centerIn: parent
                    spacing: Metrics.space16

                    InertAnimationEventChip {
                        id: inertChip
                        action: win.inertAction
                        animationsController: win.ctrl
                    }

                    StockAnimationConflictChip {
                        id: conflictChip
                        action: win.conflictAction
                        animationsController: win.ctrl
                    }
                }
            }
        )");
        hostComp.setData(qml, QUrl(QStringLiteral("qrc:/test/ChipsHost.qml")));
        QVERIFY2(hostComp.isReady(), qPrintable(hostComp.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ctrl"), QVariant::fromValue(shadersPart));
        std::unique_ptr<QObject> winObj(hostComp.createWithInitialProperties(initProps));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* inertChip = winObj->property("inertChip").value<QQuickItem*>();
        auto* conflictChip = winObj->property("conflictChip").value<QQuickItem*>();
        QVERIFY(inertChip != nullptr);
        QVERIFY(conflictChip != nullptr);

        // Per-window event is NOT inert.
        QCOMPARE(inertChip->isVisible(), false);

        // Unknown path is NOT inert.
        QVariantMap unknownAct;
        unknownAct.insert(QStringLiteral("type"), QStringLiteral("overrideAnimationShader"));
        unknownAct.insert(QStringLiteral("event"), QStringLiteral("unknown.event.path"));
        winObj->setProperty("inertAction", unknownAct);
        QCOMPARE(inertChip->isVisible(), false);

        // Windowless shader-capable event (desktop.switch) IS inert and advises Animations pages.
        QVariantMap desktopAct;
        desktopAct.insert(QStringLiteral("type"), QStringLiteral("overrideAnimationShader"));
        desktopAct.insert(QStringLiteral("event"), QStringLiteral("desktop.switch"));
        winObj->setProperty("inertAction", desktopAct);
        QCOMPARE(inertChip->isVisible(), true);
        QVERIFY(inertChip->property("tooltipText").toString().contains(QLatin1String("Animations pages")));

        // Windowless non-shader event (osd.pop) with overrideAnimationShader advises removal.
        QVariantMap osdPopAct;
        osdPopAct.insert(QStringLiteral("type"), QStringLiteral("overrideAnimationShader"));
        osdPopAct.insert(QStringLiteral("event"), QStringLiteral("osd.pop"));
        winObj->setProperty("inertAction", osdPopAct);
        QCOMPARE(inertChip->isVisible(), true);
        QVERIFY(inertChip->property("tooltipText").toString().contains(QLatin1String("takes no shader anywhere")));

        // Keyboard focus shows the Style.ToolTip and visualFocus, and hiding closes it cleanly.
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        inertChip->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(inertChip->hasActiveFocus());
        QCOMPARE(inertChip->property("visualFocus").toBool(), true);
        QObject* inertTip = inertChip->findChild<QObject*>(QStringLiteral("inertAnimationEventToolTip"));
        QVERIFY(inertTip != nullptr);
        QTRY_COMPARE(inertTip->property("visible").toBool(), true);

        // Switching back to per-window event hides chip and closes tooltip.
        QVariantMap openAct;
        openAct.insert(QStringLiteral("type"), QStringLiteral("overrideAnimationShader"));
        openAct.insert(QStringLiteral("event"), QStringLiteral("window.appearance.open"));
        winObj->setProperty("inertAction", openAct);
        QCOMPARE(inertChip->isVisible(), false);
        QTRY_COMPARE(inertTip->property("visible").toBool(), false);

        // StockAnimationConflictChip: visible for minimize with non-empty effectId,
        // and keyboard Tab focus shows its Style.ToolTip + visualFocus.
        QCOMPARE(conflictChip->isVisible(), true);
        QVERIFY(conflictChip->property("tooltipText").toString().contains(QLatin1String("minimize")));
        conflictChip->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(conflictChip->hasActiveFocus());
        QCOMPARE(conflictChip->property("visualFocus").toBool(), true);
        QObject* conflictTip = conflictChip->findChild<QObject*>(QStringLiteral("stockAnimationConflictToolTip"));
        QVERIFY(conflictTip != nullptr);
        QTRY_COMPARE(conflictTip->property("visible").toBool(), true);

        // Visible for placeIn with maximize copy.
        QVariantMap placeInAct;
        placeInAct.insert(QStringLiteral("type"), QStringLiteral("overrideAnimationShader"));
        placeInAct.insert(QStringLiteral("event"), QStringLiteral("window.movement.placeIn"));
        placeInAct.insert(QStringLiteral("effectId"), firstPackId);
        winObj->setProperty("conflictAction", placeInAct);
        QCOMPARE(conflictChip->isVisible(), true);
        QVERIFY(conflictChip->property("tooltipText").toString().contains(QLatin1String("maximize")));

        // Empty effectId sentinel hides conflict chip and closes its tooltip.
        placeInAct.insert(QStringLiteral("effectId"), QString());
        winObj->setProperty("conflictAction", placeInAct);
        QCOMPARE(conflictChip->isVisible(), false);
        QTRY_COMPARE(conflictTip->property("visible").toBool(), false);

        // Tree-assigned pack on minimize suppresses stock effect -> conflict chip hides.
        QVariantMap minAct;
        minAct.insert(QStringLiteral("type"), QStringLiteral("overrideAnimationShader"));
        minAct.insert(QStringLiteral("event"), QStringLiteral("window.appearance.minimize"));
        minAct.insert(QStringLiteral("effectId"), firstPackId);
        winObj->setProperty("conflictAction", minAct);
        QCOMPARE(conflictChip->isVisible(), true);

        QVERIFY(QMetaObject::invokeMethod(shadersPart, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.minimize")}),
                                          Q_ARG(QString, firstPackId), Q_ARG(QVariantMap, QVariantMap{})));
        QVERIFY(written >= 0);
        QTRY_COMPARE(conflictChip->isVisible(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void banners_allStatesAndSignals()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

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
                property bool isParentNode: false
                property bool overrideActive: false
                property int shadowingChildrenCount: 0
                property int staleParamChildrenCount: 0
                property bool mirrorsDiverged: false
                property int divergentPathCount: 0
                property int writePathCount: 1
                property string parentChain: "All Windows ← Global"
                property string shaderIsolationRoot: ""
                property string shaderIsolationRootLabel: ""
                property string inheritSummary: "Ease Out · 200 ms"
                property int clearShadowingCalls: 0
                property int clearStaleParamsCalls: 0
                property alias banners: bannersItem

                width: 720
                height: 600
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                AnimationEventCardBanners {
                    id: bannersItem
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    isParentNode: win.isParentNode
                    overrideActive: win.overrideActive
                    shadowingChildrenCount: win.shadowingChildrenCount
                    staleParamChildrenCount: win.staleParamChildrenCount
                    mirrorsDiverged: win.mirrorsDiverged
                    divergentPathCount: win.divergentPathCount
                    writePathCount: win.writePathCount
                    parentChain: win.parentChain
                    shaderIsolationRoot: win.shaderIsolationRoot
                    shaderIsolationRootLabel: win.shaderIsolationRootLabel
                    inheritSummary: win.inheritSummary
                    onClearShadowingRequested: win.clearShadowingCalls = win.clearShadowingCalls + 1
                    onClearStaleParamsRequested: win.clearStaleParamsCalls = win.clearStaleParamsCalls + 1
                }
            }
        )");
        hostComp.setData(qml, QUrl(QStringLiteral("qrc:/test/BannersHost.qml")));
        QVERIFY2(hostComp.isReady(), qPrintable(hostComp.errorString()));

        std::unique_ptr<QObject> winObj(hostComp.create());
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* banners = winObj->property("banners").value<QQuickItem*>();
        QVERIFY(banners != nullptr);

        QQuickItem* infoBanner = findVisualChild(banners, QStringLiteral("inheritanceInfoBanner"));
        QQuickItem* shadowBanner = findVisualChild(banners, QStringLiteral("shadowingChildrenBanner"));
        QQuickItem* staleBanner = findVisualChild(banners, QStringLiteral("staleParamsBanner"));
        QQuickItem* mirrorBanner = findVisualChild(banners, QStringLiteral("mirrorDivergenceBanner"));
        QQuickItem* currentLabel = findVisualChild(banners, QStringLiteral("inheritSummaryLabel"));
        QVERIFY(infoBanner && shadowBanner && staleBanner && mirrorBanner && currentLabel);

        // Leaf inheriting state: info + current line visible, others hidden.
        QCOMPARE(banners->isVisible(), true);
        QCOMPARE(infoBanner->isVisible(), true);
        QVERIFY(infoBanner->property("text").toString().contains(QLatin1String("All Windows")));
        QCOMPARE(currentLabel->isVisible(), true);
        QCOMPARE(shadowBanner->isVisible(), false);
        QCOMPARE(staleBanner->isVisible(), false);
        QCOMPARE(mirrorBanner->isVisible(), false);

        // Isolated shader subtree narrows the info sentence.
        winObj->setProperty("shaderIsolationRoot", QStringLiteral("shell"));
        winObj->setProperty("shaderIsolationRootLabel", QStringLiteral("All Shell Surfaces"));
        QVERIFY(infoBanner->property("text").toString().contains(QLatin1String("not inherited from outside")));

        // Parent node with shadowing children + stale params + mirror divergence.
        winObj->setProperty("isParentNode", true);
        winObj->setProperty("overrideActive", true);
        winObj->setProperty("shadowingChildrenCount", 2);
        winObj->setProperty("staleParamChildrenCount", 1);
        winObj->setProperty("mirrorsDiverged", true);
        winObj->setProperty("divergentPathCount", 2);
        winObj->setProperty("writePathCount", 2);
        QCOMPARE(infoBanner->isVisible(), true);
        QCOMPARE(shadowBanner->isVisible(), true);
        QCOMPARE(staleBanner->isVisible(), true);
        QCOMPARE(mirrorBanner->isVisible(), true);
        QCOMPARE(currentLabel->isVisible(), false);
        QVERIFY(shadowBanner->property("text").toString().contains(QLatin1String("2 descendant events")));
        QVERIFY(staleBanner->property("text").toString().contains(QLatin1String("1 event below this one")));
        QVERIFY(mirrorBanner->property("text").toString().contains(QLatin1String("all 2 of them")));

        // Clicking banner buttons emits the remediation signals.
        QQuickItem* clearShadowBtn = findVisualChild(shadowBanner, QStringLiteral("clearShadowingButton"));
        QQuickItem* clearStaleBtn = findVisualChild(staleBanner, QStringLiteral("clearStaleParamsButton"));
        QVERIFY(clearShadowBtn && clearStaleBtn);
        QVERIFY(QMetaObject::invokeMethod(clearShadowBtn, "clicked"));
        QVERIFY(QMetaObject::invokeMethod(clearStaleBtn, "clicked"));
        QCOMPARE(winObj->property("clearShadowingCalls").toInt(), 1);
        QCOMPARE(winObj->property("clearStaleParamsCalls").toInt(), 1);

        // Leaf with active override and no divergence collapses banners completely.
        winObj->setProperty("isParentNode", false);
        winObj->setProperty("mirrorsDiverged", false);
        QCOMPARE(banners->isVisible(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void eventCard_expandCollapseToggleShaderTimingAndRevert()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* shadersPart = partOf(h, QStringLiteral("animations-transitions"), "shaders");
        QObject* presetsPart = partOf(h, QStringLiteral("animations-transitions"), "presets");
        QVERIFY(shadersPart != nullptr);
        QVERIFY(presetsPart != nullptr);

        QVariantList openEffects;
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "availableShaderEffectsForPath",
                                          Q_RETURN_ARG(QVariantList, openEffects),
                                          Q_ARG(QString, QStringLiteral("window.appearance.open"))));
        QVERIFY(!openEffects.isEmpty());

        const auto cleanup = qScopeGuard([shadersPart]() {
            QMetaObject::invokeMethod(shadersPart, "clearShaderOverrideOnPaths",
                                      Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.open")}));
            QMetaObject::invokeMethod(shadersPart, "clearOverridesUnder",
                                      Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.open")}));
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
                property var shadersObj
                property var presetsObj
                property alias card: eventCard

                width: 820
                height: 780
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                AnimationEventCard {
                    id: eventCard
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    eventPath: "window.appearance.open"
                    eventLabel: "Opened"
                    shaders: win.shadersObj
                    presets: win.presetsObj
                    collapsible: true
                }
            }
        )");
        hostComp.setData(qml, QUrl(QStringLiteral("qrc:/test/EventCardHost.qml")));
        QVERIFY2(hostComp.isReady(), qPrintable(hostComp.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("shadersObj"), QVariant::fromValue(shadersPart));
        initProps.insert(QStringLiteral("presetsObj"), QVariant::fromValue(presetsPart));
        std::unique_ptr<QObject> winObj(hostComp.createWithInitialProperties(initProps));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* card = winObj->property("card").value<QQuickItem*>();
        QVERIFY(card != nullptr);

        // Collapse and re-expand via keyboard Space on collapseButton.
        QQuickItem* collapseBtn = findVisualChild(card, QStringLiteral("collapseButton"));
        QQuickItem* cardBody = findVisualChild(card, QStringLiteral("eventCardBody"));
        QVERIFY(collapseBtn && cardBody);
        const qreal expandedHeight = card->implicitHeight();
        QVERIFY(expandedHeight > 80.0);
        QCOMPARE(cardBody->isVisible(), true);

        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        collapseBtn->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(collapseBtn->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE(card->property("expanded").toBool(), false);
        QCOMPARE(cardBody->isVisible(), false);
        QTRY_VERIFY(card->implicitHeight() < expandedHeight);

        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE(card->property("expanded").toBool(), true);
        QCOMPARE(cardBody->isVisible(), true);

        // No override switch: timing controls are directly editable.
        QCOMPARE(findVisualChild(card, QStringLiteral("overrideSwitch")), nullptr);
        QQuickItem* resetBtn = findVisualChild(card, QStringLiteral("resetOverrideButton"));
        QVERIFY(resetBtn != nullptr);
        QCOMPARE(resetBtn->isVisible(), false);

        // Duration edit owns only duration; curve stays inherited, and reset button appears.
        QQuickItem* durationSlider = findVisualChild(card, QStringLiteral("durationSlider"));
        QVERIFY(durationSlider != nullptr);
        QTRY_VERIFY(durationSlider->isVisible());
        durationSlider->setProperty("value", 360);
        QVERIFY(QMetaObject::invokeMethod(durationSlider, "moved"));
        QTRY_COMPARE(card->property("_ownsDurationOverride").toBool(), true);
        QCOMPARE(card->property("_ownsCurveOverride").toBool(), false);
        QCOMPARE(card->property("overrideEnabled").toBool(), true);
        QCOMPARE(resetBtn->isVisible(), true);

        // Revert duration clears only duration and keeps timing editor open.
        QQuickItem* durationRevert = findVisualChild(card, QStringLiteral("durationRevertLink"));
        QVERIFY(durationRevert != nullptr);
        QTRY_VERIFY(durationRevert->isVisible());
        QVERIFY(QMetaObject::invokeMethod(durationRevert, "clicked"));
        QTRY_COMPARE(card->property("_ownsDurationOverride").toBool(), false);
        QCOMPARE(durationSlider->isVisible(), true);
        QCOMPARE(resetBtn->isVisible(), false);

        // Pick a shader from the combo -> stores shader override and expands shader body.
        QQuickItem* removeShader = findVisualChild(card, QStringLiteral("shaderRemoveButton"));
        QVERIFY(removeShader != nullptr);
        QObject* removeTip = removeShader->findChild<QObject*>(QStringLiteral("hoverTip"));
        QVERIFY(removeTip != nullptr);
        QVERIFY(!removeTip->property("text").toString().isEmpty());
        QCOMPARE(removeTip->property("text").toString(), removeShader->property("text").toString());

        QQuickItem* shaderCombo = findVisualChild(card, QStringLiteral("shaderPickerCombo"));
        QVERIFY(shaderCombo != nullptr);
        QVERIFY(QMetaObject::invokeMethod(shaderCombo, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(card->property("_ownsShaderPack").toBool(), true);
        QVERIFY(!card->property("currentShaderEffectId").toString().isEmpty());

        // Collapsing while shader section is expanded must deactivate PackPreview
        // (shaderPreviewController becomes null), and re-expanding restores it.
        QQuickItem* profileEditor = findVisualChild(card, QStringLiteral("eventCardGroup"));
        QVERIFY(profileEditor != nullptr);
        QQuickItem* packPreview = nullptr;
        for (QQuickItem* child : card->findChildren<QQuickItem*>()) {
            if (child && child->metaObject()->indexOfProperty("previewController") >= 0
                && child->metaObject()->indexOfProperty("previewActive") >= 0) {
                packPreview = child;
                break;
            }
        }
        QVERIFY(packPreview != nullptr);
        QVERIFY(packPreview->property("previewController").value<QObject*>() != nullptr);
        QVERIFY(QMetaObject::invokeMethod(collapseBtn, "clicked"));
        QTRY_COMPARE(card->property("expanded").toBool(), false);
        QTRY_VERIFY(packPreview->property("previewController").value<QObject*>() == nullptr);
        QVERIFY(QMetaObject::invokeMethod(collapseBtn, "clicked"));
        QTRY_COMPARE(card->property("expanded").toBool(), true);
        QTRY_VERIFY(packPreview->property("previewController").value<QObject*>() != nullptr);

        // Reset button removes both shader and timing overrides cleanly.
        durationSlider->setProperty("value", 310);
        QVERIFY(QMetaObject::invokeMethod(durationSlider, "moved"));
        QTRY_COMPARE(card->property("_ownsDurationOverride").toBool(), true);
        QCOMPARE(resetBtn->isVisible(), true);
        QVERIFY(QMetaObject::invokeMethod(resetBtn, "clicked"));
        QTRY_COMPARE(card->property("overrideEnabled").toBool(), false);
        QCOMPARE(card->property("_ownsDurationOverride").toBool(), false);
        QCOMPARE(card->property("_ownsShaderPack").toBool(), false);
        QCOMPARE(resetBtn->isVisible(), false);

        // Explicit "None" shader override blocks inheritance: overrideEnabled stays false,
        // while _storesShaderOverride exposes the Reset button and clears the sentinel.
        QVERIFY(QMetaObject::invokeMethod(shaderCombo, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(card->property("_shaderBlocksInherited").toBool(), true);
        QCOMPARE(card->property("_storesShaderOverride").toBool(), true);
        QCOMPARE(card->property("overrideEnabled").toBool(), false);
        QCOMPARE(resetBtn->isVisible(), true);
        QVERIFY(QMetaObject::invokeMethod(resetBtn, "clicked"));
        QTRY_COMPARE(card->property("_storesShaderOverride").toBool(), false);
        QCOMPARE(card->property("_shaderBlocksInherited").toBool(), false);
        QCOMPARE(resetBtn->isVisible(), false);

        // Non-shader event (osd.pop): timing controls stay directly editable without a switch.
        card->setProperty("eventPath", QStringLiteral("osd.pop"));
        card->setProperty("eventLabel", QStringLiteral("Shown again"));
        QTRY_COMPARE(card->property("_shaderLegSupported").toBool(), false);
        QCOMPARE(profileEditor->isVisible(), true);
        QCOMPARE(durationSlider->isVisible(), true);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void transitionsMotionAndSimplePages_tabsRevealAndMirrorDivergence()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* transitionsCtrl = h.controller(QStringLiteral("animations-transitions"));
        QObject* motionCtrl = h.controller(QStringLiteral("animations-motion"));
        QObject* simpleCtrl = h.controller(QStringLiteral("animations-simple"));
        QVERIFY(transitionsCtrl != nullptr);
        QVERIFY(motionCtrl != nullptr);
        QVERIFY(simpleCtrl != nullptr);

        QObject* shadersPart = partOf(h, QStringLiteral("animations-transitions"), "shaders");
        QVERIFY(shadersPart != nullptr);

        const auto cleanup = qScopeGuard([shadersPart]() {
            const QStringList paths{QStringLiteral("window.appearance.open"),
                                    QStringLiteral("window.appearance.close")};
            QMetaObject::invokeMethod(shadersPart, "clearOverridesUnder", Q_ARG(QStringList, paths));
            QMetaObject::invokeMethod(shadersPart, "clearShaderOverrideOnPaths", Q_ARG(QStringList, paths));
        });

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        // ── AnimationsTransitionsPage (5 tabs, startsWithTabs, cross-tab reveal) ──
        {
            std::unique_ptr<QObject> winObj = createWindowHost(
                engine, h.qmlSource(QStringLiteral("animations-transitions")), transitionsCtrl, &h.app, true);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));

            QTRY_COMPARE(page->property("startsWithTabs").toBool(), true);
            QQuickItem* tabSlot = findVisualChild(page, QStringLiteral("animationsTransitionsTabSlot"));
            QVERIFY(tabSlot != nullptr);
            QCOMPARE(tabSlot->property("count").toInt(), 5);
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("windows"));

            QQuickItem* openCard = nullptr;
            QTRY_VERIFY((openCard = findVisualChild(page, QStringLiteral("animationEventCard_window.appearance.open")))
                        != nullptr);
            QQuickItem* parentCard = nullptr;
            QTRY_VERIFY((parentCard = findVisualChild(page, QStringLiteral("animationEventCard_window.appearance")))
                        != nullptr);
            QVERIFY(parentCard->height() > 0);
            QCOMPARE(parentCard->property("eventLabel").toString(), QStringLiteral("All windows"));

            // Collapse the Opened card, then reveal its anchor -> SettingsFlickable expands it.
            openCard->setProperty("expanded", false);
            QCOMPARE(openCard->property("expanded").toBool(), false);
            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("window.appearance.open")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("window.appearance.open")))));
            QTRY_COMPARE(openCard->property("expanded").toBool(), true);

            // Revealing an anchor on another tab switches to that tab and builds its card.
            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("desktop.switch")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("desktop.switch")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("workspaces"));
            QQuickItem* workspaceCard = nullptr;
            QTRY_VERIFY((workspaceCard = findVisualChild(page, QStringLiteral("animationEventCard_desktop.switch")))
                        != nullptr);
            QCOMPARE(workspaceCard->property("eventLabel").toString(), QStringLiteral("Workspace changes"));

            // Switch through the remaining tabs and verify their new event names.
            bool switched = false;
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("osds"))));
            QVERIFY(switched);
            QQuickItem* osdPopCard = nullptr;
            QTRY_VERIFY((osdPopCard = findVisualChild(page, QStringLiteral("animationEventCard_osd.pop"))) != nullptr);
            QCOMPARE(osdPopCard->property("eventLabel").toString(), QStringLiteral("Shown again"));

            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("shell"))));
            QVERIFY(switched);
            QQuickItem* shellShowCard = nullptr;
            QTRY_VERIFY(
                (shellShowCard = findVisualChild(page, QStringLiteral("animationEventCard_shell.appletPopup.show")))
                != nullptr);
            QCOMPARE(shellShowCard->property("eventLabel").toString(), QStringLiteral("Bar popup shown"));
            QTest::qWait(20);
        }

        // ── AnimationsMotionPage (6 tabs, startsWithTabs, cross-tab reveal) ──
        {
            std::unique_ptr<QObject> winObj =
                createWindowHost(engine, h.qmlSource(QStringLiteral("animations-motion")), motionCtrl, &h.app, true);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));

            QTRY_COMPARE(page->property("startsWithTabs").toBool(), true);
            QQuickItem* tabSlot = findVisualChild(page, QStringLiteral("animationsMotionTabSlot"));
            QVERIFY(tabSlot != nullptr);
            QCOMPARE(tabSlot->property("count").toInt(), 6);
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("windows"));

            QQuickItem* layoutSwitchCard = nullptr;
            QTRY_VERIFY((layoutSwitchCard =
                             findVisualChild(page, QStringLiteral("animationEventCard_window.movement.layoutSwitch")))
                        != nullptr);
            QCOMPARE(layoutSwitchCard->property("eventLabel").toString(), QStringLiteral("New layout"));

            // Reveal Dragging, Scrolling, and Layout editor tabs via anchors.
            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("window.movement.move")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("window.movement.move")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("dragging"));
            QQuickItem* dragCard = nullptr;
            QTRY_VERIFY((dragCard = findVisualChild(page, QStringLiteral("animationEventCard_window.movement.move")))
                        != nullptr);
            QCOMPARE(dragCard->property("eventLabel").toString(), QStringLiteral("Dragged windows"));

            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("scrolling.view")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("scrolling.view")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("scrolling"));
            QQuickItem* stripCard = nullptr;
            QTRY_VERIFY((stripCard = findVisualChild(page, QStringLiteral("animationEventCard_scrolling.view")))
                        != nullptr);
            QCOMPARE(stripCard->property("eventLabel").toString(), QStringLiteral("Strip moves"));

            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("editor.snapIn")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("editor.snapIn")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("layout-editor"));
            QQuickItem* editorCard = nullptr;
            QTRY_VERIFY((editorCard = findVisualChild(page, QStringLiteral("animationEventCard_editor.snapIn")))
                        != nullptr);
            QCOMPARE(editorCard->property("eventLabel").toString(), QStringLiteral("Fill into a zone"));
            QTest::qWait(20);
        }

        // ── Hidden-tab shader preview gating (Transitions: Windows -> OSDs -> Windows) ──
        {
            QVariantList openEffects;
            QVERIFY(QMetaObject::invokeMethod(shadersPart, "availableShaderEffectsForPath",
                                              Q_RETURN_ARG(QVariantList, openEffects),
                                              Q_ARG(QString, QStringLiteral("window.appearance.open"))));
            QVERIFY(!openEffects.isEmpty());
            const QString packId = openEffects.first().toMap().value(QStringLiteral("id")).toString();
            QVERIFY(!packId.isEmpty());

            int wrote = -1;
            QVERIFY(QMetaObject::invokeMethod(shadersPart, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, wrote),
                                              Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.open")}),
                                              Q_ARG(QString, packId), Q_ARG(QVariantMap, QVariantMap{})));
            QVERIFY(wrote >= 0);

            std::unique_ptr<QObject> winObj = createWindowHost(
                engine, h.qmlSource(QStringLiteral("animations-transitions")), transitionsCtrl, &h.app, true);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));

            QQuickItem* openCard = nullptr;
            QTRY_VERIFY((openCard = findVisualChild(page, QStringLiteral("animationEventCard_window.appearance.open")))
                        != nullptr);
            QQuickItem* shaderHeader = findVisualChild(openCard, QStringLiteral("shaderHeaderButton"));
            QVERIFY(shaderHeader != nullptr);
            QTRY_VERIFY(shaderHeader->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(shaderHeader, "clicked"));

            QQuickItem* packPreview = nullptr;
            for (QQuickItem* child : openCard->findChildren<QQuickItem*>()) {
                if (child && child->metaObject()->indexOfProperty("previewKind") >= 0
                    && child->metaObject()->indexOfProperty("showPlaceholder") >= 0) {
                    packPreview = child;
                    break;
                }
            }
            QVERIFY(packPreview != nullptr);

            QQuickItem* paneLoader = nullptr;
            for (QQuickItem* child : packPreview->findChildren<QQuickItem*>()) {
                if (child && child->metaObject()->indexOfProperty("sourceComponent") >= 0
                    && child->metaObject()->indexOfProperty("active") >= 0) {
                    paneLoader = child;
                    break;
                }
            }
            QVERIFY(paneLoader != nullptr);
            QTRY_COMPARE(paneLoader->property("active").toBool(), true);
            QVERIFY(packPreview->property("previewController").value<QObject*>() != nullptr);

            // Switch to On-screen displays -> hidden-tab preview deactivates without nulling previewController.
            bool switched = false;
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("osds"))));
            QVERIFY(switched);
            QTRY_COMPARE(paneLoader->property("active").toBool(), false);
            QVERIFY(packPreview->property("previewController").value<QObject*>() != nullptr);

            // Switch back to Windows -> preview reactivates.
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("windows"))));
            QVERIFY(switched);
            QTRY_COMPARE(paneLoader->property("active").toBool(), true);

            QMetaObject::invokeMethod(shadersPart, "clearShaderOverrideOnPaths",
                                      Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.open")}));
        }

        // ── AnimationsMotionPage: deep revealAnchor("cursor.click") lands in viewport
        //    and switching from deeply scrolled Controls to Dragging resets scroll bounds ──
        {
            std::unique_ptr<QObject> winObj =
                createWindowHost(engine, h.qmlSource(QStringLiteral("animations-motion")), motionCtrl, &h.app, true);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));

            QQuickItem* tabSlot = findVisualChild(page, QStringLiteral("animationsMotionTabSlot"));
            QVERIFY(tabSlot != nullptr);
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("windows"));

            // Reveal cursor.click from the initial Windows tab -> switches to Controls and
            // settles with cursor.click inside the visible viewport.
            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("cursor.click")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("cursor.click")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("controls"));
            QQuickItem* cursorClickCard = nullptr;
            QTRY_VERIFY((cursorClickCard = findVisualChild(page, QStringLiteral("animationEventCard_cursor.click")))
                        != nullptr);
            QTest::qWait(80);
            auto* contentItem = page->property("contentItem").value<QQuickItem*>();
            QVERIFY(contentItem != nullptr);
            const qreal cardTop = cursorClickCard->mapToItem(contentItem, QPointF(0.0, 0.0)).y();
            const qreal cardBottom = cardTop + cursorClickCard->height();
            const qreal viewTop = page->property("contentY").toReal();
            const qreal viewBottom = viewTop + page->height();
            QVERIFY2(cardTop >= viewTop - 1.0 && cardTop < viewBottom && cardBottom > viewTop,
                     qPrintable(QStringLiteral("cursor.click [%1..%2] outside viewport [%3..%4] (card height=%5)")
                                    .arg(cardTop)
                                    .arg(cardBottom)
                                    .arg(viewTop)
                                    .arg(viewBottom)
                                    .arg(cursorClickCard->height())));

            // Deeply scroll the tall Controls tab, then switch to the shorter Dragging tab ->
            // contentY resets within bounds and the Dragging card builds and is visible.
            page->setProperty("contentY", 3000.0);
            QTRY_VERIFY(page->property("contentY").toReal() >= 2500.0);
            bool switched = false;
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("dragging"))));
            QVERIFY(switched);
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("dragging"));
            QQuickItem* dragCard = nullptr;
            QTRY_VERIFY((dragCard = findVisualChild(page, QStringLiteral("animationEventCard_window.movement.move")))
                        != nullptr);
            const qreal topMargin = page->property("topMargin").toReal();
            const qreal afterY = page->property("contentY").toReal();
            const qreal maxAllowedY = qMax(-topMargin, page->property("contentHeight").toReal() - page->height());
            QVERIFY2(
                afterY >= -topMargin - 1.0 && afterY <= maxAllowedY + 1.0,
                qPrintable(
                    QStringLiteral("contentY=%1 out of bounds [%2..%3]").arg(afterY).arg(-topMargin).arg(maxAllowedY)));
        }

        // ── AnimationsSimplePage (mirror divergence on open/close) ────────
        {
            QVariantMap closeProfile;
            closeProfile.insert(QStringLiteral("duration"), 480);
            int wrote = -1;
            QVERIFY(
                QMetaObject::invokeMethod(shadersPart, "setOverrideMergedOnPaths", Q_RETURN_ARG(int, wrote),
                                          Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.close")}),
                                          Q_ARG(QVariantMap, closeProfile), Q_ARG(QVariant, QVariant())));
            QVERIFY(wrote >= 0);

            std::unique_ptr<QObject> winObj =
                createWindowHost(engine, h.qmlSource(QStringLiteral("animations-simple")), simpleCtrl, &h.app, true);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));

            QTRY_VERIFY(findVisualChild(page, QStringLiteral("sectionGlobalAnimationDefaults")) != nullptr);
            QTRY_VERIFY(findVisualChild(page, QStringLiteral("animationWindowFilterCard")) != nullptr);

            // Scroll down so the first event card ("window.appearance.open") builds in view.
            page->setProperty("contentY", 500.0);
            QQuickItem* openCloseCard = nullptr;
            QTRY_VERIFY(
                (openCloseCard = findVisualChild(page, QStringLiteral("animationEventCard_window.appearance.open")))
                != nullptr);
            QTRY_COMPARE(openCloseCard->property("_mirrorsDiverged").toBool(), true);
            QQuickItem* mirrorBanner = findVisualChild(openCloseCard, QStringLiteral("mirrorDivergenceBanner"));
            QVERIFY(mirrorBanner != nullptr);
            QTRY_VERIFY(mirrorBanner->isVisible());
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// Destroying the consolidated animation pages (via Loader deactivation as
    /// PageHost does, or direct window teardown) must not emit "invalid context"
    /// warnings from anchor unregistration.
    void consolidatedAnimationPages_teardownHasNoInvalidContextWarnings()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("invalid context")));

        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        struct Case
        {
            QString pageId;
            QStringList expectedAnchors;
        };
        const QList<Case> cases{
            {QStringLiteral("animations-general"),
             {QStringLiteral("multipleWindows"), QStringLiteral("staggerDelay"),
              QStringLiteral("globalAnimationDefaults"), QStringLiteral("windowFiltering")}},
            {QStringLiteral("animations-transitions"),
             {QStringLiteral("window.appearance.open"), QStringLiteral("osd.show"),
              QStringLiteral("popup.zoneSelector.show"), QStringLiteral("desktop.switch"),
              QStringLiteral("shell.appletPopup.show")}},
            {QStringLiteral("animations-motion"),
             {QStringLiteral("window.movement.placeIn"), QStringLiteral("window.movement.move"),
              QStringLiteral("scrolling.view"), QStringLiteral("panel.slideIn"), QStringLiteral("widget.hover"),
              QStringLiteral("cursor.hover"), QStringLiteral("editor.snapIn")}},
            {QStringLiteral("animations-simple"),
             {QStringLiteral("globalAnimationDefaults"), QStringLiteral("window.appearance.open"),
              QStringLiteral("desktop.switch")}},
        };

        QQmlEngine engine;
        for (const Case& entry : cases) {
            auto* controller = h.controller(entry.pageId);
            QVERIFY2(controller != nullptr, qPrintable(entry.pageId));

            for (const bool deactivateViaLoader : {true, false}) {
                std::unique_ptr<QObject> winObj =
                    createWindowHost(engine, h.qmlSource(entry.pageId), controller, &h.app, true);
                QVERIFY2(winObj != nullptr, qPrintable(entry.pageId));

                QQuickWindow* window = nullptr;
                QQuickItem* page = nullptr;
                QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(entry.pageId));

                QQuickItem* anchorHost = page->property("_searchAnchors").isValid() ? page : nullptr;
                if (anchorHost == nullptr) {
                    const auto items = page->findChildren<QQuickItem*>();
                    for (QQuickItem* child : items) {
                        if (child->property("_searchAnchors").isValid()) {
                            anchorHost = child;
                            break;
                        }
                    }
                }
                QVERIFY2(anchorHost != nullptr, qPrintable(entry.pageId));

                for (const QString& anchor : entry.expectedAnchors) {
                    QTRY_VERIFY2(anchorHost->property("_searchAnchors").toMap().contains(anchor),
                                 qPrintable(entry.pageId + QLatin1Char(':') + anchor));
                }

                const QPointer<QQuickItem> pageGuard(page);
                if (deactivateViaLoader) {
                    auto* loader = window->findChild<QQuickItem*>(QStringLiteral("pageLoader"));
                    QVERIFY2(loader != nullptr, qPrintable(entry.pageId));
                    QVERIFY2(loader->setProperty("active", false), qPrintable(entry.pageId));
                    QTRY_VERIFY2(pageGuard.isNull(), qPrintable(entry.pageId));
                }

                winObj.reset();
                QCoreApplication::processEvents();
                QTRY_VERIFY2(pageGuard.isNull(), qPrintable(entry.pageId));
            }
        }
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* transitionsCtrl = h.controller(QStringLiteral("animations-transitions"));
        QObject* simpleCtrl = h.controller(QStringLiteral("animations-simple"));
        QObject* shadersPart = partOf(h, QStringLiteral("animations-transitions"), "shaders");
        QObject* presetsPart = partOf(h, QStringLiteral("animations-transitions"), "presets");
        QVERIFY(transitionsCtrl && simpleCtrl && shadersPart && presetsPart);

        QVariantList winEffects;
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "availableShaderEffectsForPath",
                                          Q_RETURN_ARG(QVariantList, winEffects),
                                          Q_ARG(QString, QStringLiteral("window.appearance.open"))));
        QVERIFY(!winEffects.isEmpty());
        const QString firstPackId = winEffects.first().toMap().value(QStringLiteral("id")).toString();
        const QString secondPackId =
            winEffects.size() > 1 ? winEffects.at(1).toMap().value(QStringLiteral("id")).toString() : firstPackId;

        const auto cleanup = qScopeGuard([shadersPart]() {
            const QStringList paths{
                QStringLiteral("window.appearance"),       QStringLiteral("window.appearance.open"),
                QStringLiteral("window.appearance.close"), QStringLiteral("window.appearance.minimize"),
                QStringLiteral("window.movement.placeIn"), QStringLiteral("window.movement.placeOut"),
            };
            QMetaObject::invokeMethod(shadersPart, "clearShaderOverrideOnPaths", Q_ARG(QStringList, paths));
            QMetaObject::invokeMethod(shadersPart, "clearOverridesUnder", Q_ARG(QStringList, paths));
        });

        // Seed parent pack + shadowing child + timing override + unsuppressed placement legs so
        // renders show rich banners, both rule chips, expanded controls, and preview pane.
        int written = -1;
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance")}),
                                          Q_ARG(QString, firstPackId), Q_ARG(QVariantMap, QVariantMap{})));
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.open")}),
                                          Q_ARG(QString, secondPackId), Q_ARG(QVariantMap, QVariantMap{})));
        const QStringList placementLegs{QStringLiteral("window.movement.placeIn"),
                                        QStringLiteral("window.movement.placeOut")};
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, placementLegs), Q_ARG(QString, QString()),
                                          Q_ARG(QVariantMap, QVariantMap{})));
        QVariantMap timingProfile;
        timingProfile.insert(QStringLiteral("duration"), 280);
        QVERIFY(QMetaObject::invokeMethod(shadersPart, "setOverrideMergedOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{QStringLiteral("window.appearance.open")}),
                                          Q_ARG(QVariantMap, timingProfile), Q_ARG(QVariant, QVariant())));

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString renderDir = qEnvironmentVariable("PHOSPHOR_RENDER_DIR");
        if (!renderDir.isEmpty()) {
            QVERIFY(QDir().mkpath(renderDir));
        }

        const auto saveShot = [&](QQuickWindow* win, const QString& filename, bool checkDarkPurity) {
            QTest::qWait(80);
            const QImage img = win->grabWindow();
            QVERIFY2(!img.isNull(), qPrintable(filename));
            QVERIFY2(imageHasVisualVariance(img), qPrintable(filename + QStringLiteral(" is blank/flat")));
            if (checkDarkPurity) {
                const double bright = brightPixelRatio(img);
                QVERIFY2(bright < 0.08,
                         qPrintable(QStringLiteral("%1 has too many bright-white pixels in dark mode (%2%)")
                                        .arg(filename)
                                        .arg(bright * 100.0, 0, 'f', 1)));
            }
            if (!renderDir.isEmpty()) {
                QVERIFY2(img.save(renderDir + QLatin1Char('/') + filename), qPrintable(filename));
            }
        };

        // 1. AnimationsTransitionsPage (dark & light) with parent shadowing banner + expanded/collapsed cards
        for (const bool dark : {true, false}) {
            std::unique_ptr<QObject> winObj =
                createWindowHost(engine, h.qmlSource(QStringLiteral("animations-transitions")), transitionsCtrl, &h.app,
                                 dark, 1080, 960);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));

            QQuickItem* parentCard = nullptr;
            QQuickItem* openCard = nullptr;
            QQuickItem* closeCard = nullptr;
            QTRY_VERIFY((parentCard = findVisualChild(page, QStringLiteral("animationEventCard_window.appearance")))
                        != nullptr);
            QTRY_VERIFY((openCard = findVisualChild(page, QStringLiteral("animationEventCard_window.appearance.open")))
                        != nullptr);
            QTRY_VERIFY(
                (closeCard = findVisualChild(page, QStringLiteral("animationEventCard_window.appearance.close")))
                != nullptr);
            // Keep parent + open expanded (with shader editor expanded on open) and collapse close to show both states.
            closeCard->setProperty("expanded", false);
            QQuickItem* openShaderHeader = findVisualChild(openCard, QStringLiteral("shaderHeaderButton"));
            if (openShaderHeader && openShaderHeader->isEnabled()) {
                QVERIFY(QMetaObject::invokeMethod(openShaderHeader, "clicked"));
            }
            saveShot(window,
                     dark ? QStringLiteral("animations-transitions-dark.png")
                          : QStringLiteral("animations-transitions-light.png"),
                     dark);
        }

        // 2. AnimationsSimplePage (dark & light) scrolled to show GlobalTimingDefaultsCard + ported event cards
        for (const bool dark : {true, false}) {
            std::unique_ptr<QObject> winObj = createWindowHost(engine, h.qmlSource(QStringLiteral("animations-simple")),
                                                               simpleCtrl, &h.app, dark, 1080, 1080);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));

            QTRY_VERIFY(findVisualChild(page, QStringLiteral("sectionGlobalAnimationDefaults")) != nullptr);
            QTRY_VERIFY(findVisualChild(page, QStringLiteral("animationWindowFilterCard")) != nullptr);
            // Scroll slightly so both the global defaults/filter cards and the ported event cards appear together.
            page->setProperty("contentY", 260.0);
            QTRY_VERIFY(findVisualChild(page, QStringLiteral("animationEventCard_window.appearance.open")) != nullptr);
            saveShot(window,
                     dark ? QStringLiteral("animations-simple-dark.png")
                          : QStringLiteral("animations-simple-light.png"),
                     dark);
        }

        // 3. Close-up of expanded AnimationEventCard with banners, chips, pack editor, and timing controls (dark &
        // light)
        for (const bool dark : {true, false}) {
            QQmlComponent closeupComp(&engine);
            const QByteArray qml = QByteArrayLiteral(R"(
                import QtQuick
                import Phosphor.Design
                import Phosphor.Style as Style
                import org.phosphor.placementsettings
                Style.ApplicationWindow {
                    id: win
                    property bool darkMode: true
                    property var shadersObj
                    property var presetsObj
                    property alias eventCard: expandedCard

                    width: 820
                    height: 980
                    visible: true
                    color: Theme.surface

                    Component.onCompleted: {
                        Motion.reduced = true;
                        Theme.followDesktop = false;
                        Theme.scheme = darkMode ? "dark" : "light";
                    }

                    Flickable {
                        anchors.fill: parent
                        anchors.margins: Metrics.pageMargin
                        contentWidth: width
                        contentHeight: col.implicitHeight
                        clip: true

                        Column {
                            id: col
                            width: parent.width
                            spacing: Metrics.gapLoose

                            SettingGroup {
                                width: parent.width

                                SettingRow {
                                    text: "Rule action indicators"
                                    Row {
                                        spacing: Metrics.space12
                                        StockAnimationConflictChip {
                                            action: ({ "type": "overrideAnimationShader", "event": "window.movement.placeIn", "effectId": "pack" })
                                            animationsController: win.shadersObj
                                        }
                                        InertAnimationEventChip {
                                            action: ({ "type": "overrideAnimationShader", "event": "desktop.switch", "effectId": "pack" })
                                            animationsController: win.shadersObj
                                        }
                                    }
                                }
                            }

                            AnimationEventCard {
                                id: expandedCard
                                width: parent.width
                                eventPath: "window.appearance"
                                eventLabel: "All Windows"
                                shaders: win.shadersObj
                                presets: win.presetsObj
                                isParentNode: true
                                collapsible: true
                            }
                        }
                    }
                }
            )");
            closeupComp.setData(qml, QUrl(QStringLiteral("qrc:/test/EventCardCloseup.qml")));
            QVERIFY2(closeupComp.isReady(), qPrintable(closeupComp.errorString()));

            QVariantMap initProps;
            initProps.insert(QStringLiteral("darkMode"), dark);
            initProps.insert(QStringLiteral("shadersObj"), QVariant::fromValue(shadersPart));
            initProps.insert(QStringLiteral("presetsObj"), QVariant::fromValue(presetsPart));
            std::unique_ptr<QObject> winObj(closeupComp.createWithInitialProperties(initProps));
            QVERIFY(winObj != nullptr);
            auto* window = qobject_cast<QQuickWindow*>(winObj.get());
            QVERIFY(window != nullptr);
            QVERIFY(QTest::qWaitForWindowExposed(window));

            auto* card = winObj->property("eventCard").value<QQuickItem*>();
            QVERIFY(card != nullptr);
            QQuickItem* shaderHeader = findVisualChild(card, QStringLiteral("shaderHeaderButton"));
            if (shaderHeader && shaderHeader->isEnabled()) {
                QVERIFY(QMetaObject::invokeMethod(shaderHeader, "clicked"));
            }
            saveShot(window,
                     dark ? QStringLiteral("animations-event-card-expanded-dark.png")
                          : QStringLiteral("animations-event-card-expanded-light.png"),
                     dark);
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementAnimationsEventCards)
#include "test_placement_animations_event_cards.moc"
