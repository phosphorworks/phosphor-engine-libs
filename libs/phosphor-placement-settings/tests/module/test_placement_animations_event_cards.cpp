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
//   * AnimationEventTab, AnimationEventRow and AnimationEventRows on
//     AnimationsTransitionsPage (5 tabs) and AnimationsMotionPage (6 tabs):
//     the summary, the own values and their reset buttons
//   * AnimationEventCardColumn, AnimationEventCardList
//     and AnimationsSimplePage (GlobalTimingDefaultsCard + mirror divergence)
//   * Teardown with no invalid-context anchor warnings
//   * Offscreen software renders (dark + light, exported via PHOSPHOR_RENDER_DIR):
//     animations-{transitions,motion}-<tab>-{dark,light}.png, also with open
//     rows, the list of packs and the dialog of the curve,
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
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQmlProperty>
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
    for (const QString& packName : {QStringLiteral("shared"), QStringLiteral("apparition"), QStringLiteral("aura-glow"),
                                    QStringLiteral("dissolve"), QStringLiteral("fade"), QStringLiteral("fly-in")}) {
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

// The rows of the tab that shows.
QList<QQuickItem*> eventRows(QQuickItem* node)
{
    QList<QQuickItem*> rows;
    if (!node->isVisible()) {
        return rows;
    }
    if (node->objectName().startsWith(QLatin1String("animationEventRow_"))) {
        return {node};
    }
    for (QQuickItem* child : node->childItems()) {
        rows += eventRows(child);
    }
    return rows;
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

/// A page controller that has only the parts that a test gives.
class PartsController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap parts MEMBER m_parts CONSTANT)

public:
    explicit PartsController(const QVariantMap& parts)
        : m_parts(parts)
    {
    }

private:
    QVariantMap m_parts;
};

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
            files.size() >= 18,
            qPrintable(
                QStringLiteral("Expected at least 18 files under qml/pages/animations/, found %1").arg(files.size())));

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
            QStringLiteral("qml/pages/animations/AnimationEventState.qml"),
            QStringLiteral("qml/pages/animations/AnimationEventTab.qml"),
            QStringLiteral("qml/pages/animations/AnimationEventRow.qml"),
            QStringLiteral("qml/pages/animations/AnimationEventRows.qml"),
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

    void motionPage_namesTheLayoutEditorAsTheHostDoes_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("title");
        QTest::addColumn<QString>("accessibleName");
        QTest::addColumn<QString>("heading");
        QTest::addColumn<QString>("sameText");
        QTest::newRow("no name") << QString() << QStringLiteral("Layout editor")
                                 << QStringLiteral("Layout editor motion animations")
                                 << QStringLiteral("All layout editor events")
                                 << QStringLiteral("Same as all layout editor events");
        QTest::newRow("name") << QStringLiteral("Zone Painter") << QStringLiteral("Zone Painter")
                              << QStringLiteral("Zone Painter motion animations")
                              << QStringLiteral("All Zone Painter events")
                              << QStringLiteral("Same as all Zone Painter events");
    }

    /// The host gives the name of its layout editor. Without a name, the texts are neutral.
    void motionPage_namesTheLayoutEditorAsTheHostDoes()
    {
        QFETCH(QString, name);
        QFETCH(QString, title);
        QFETCH(QString, accessibleName);
        QFETCH(QString, heading);
        QFETCH(QString, sameText);

        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QString pageId = QStringLiteral("animations-motion");
        QVariantMap parts = h.parts(pageId);
        QVERIFY(parts.contains(QStringLiteral("layoutEditorName")));
        parts.insert(QStringLiteral("layoutEditorName"), name);
        PartsController controller(parts);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });
        std::unique_ptr<QObject> winObj = createWindowHost(engine, h.qmlSource(pageId), &controller, &h.app);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));

        bool switched = false;
        QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, QStringLiteral("layout-editor"))));
        QVERIFY(switched);
        QQuickItem* tab = nullptr;
        QTRY_VERIFY((tab = findVisualChild(page, QStringLiteral("motionLayoutEditorTab"))) != nullptr);
        QCOMPARE(QQmlProperty::read(tab, QStringLiteral("Accessible.name"), qmlContext(tab)).toString(),
                 accessibleName);
        QCOMPARE(tab->property("sameText").toString(), sameText);
        QQuickItem* group = nullptr;
        QTRY_VERIFY((group = findVisualChild(page, QStringLiteral("animationEventGroup_editor"))) != nullptr);
        QCOMPARE(group->property("text").toString(), heading);

        QQuickItem* tabSlot = findVisualChild(page, QStringLiteral("animationsMotionTabSlot"));
        QVERIFY(tabSlot != nullptr);
        QQmlExpression editorTab(qmlContext(tabSlot), tabSlot,
                                 QStringLiteral("builtInTabs.find(tab => tab.tabId === \"layout-editor\").title"));
        QCOMPARE(editorTab.evaluate().toString(), title);
        QVERIFY2(!editorTab.hasError(), qPrintable(editorTab.error().toString()));

        const QString renderDir = qEnvironmentVariable("PHOSPHOR_RENDER_DIR");
        if (!renderDir.isEmpty()) {
            QVERIFY(QDir().mkpath(renderDir));
            // The mark of the selected tab moves on a spring.
            QTest::qWait(1500);
            const QString file = name.isEmpty() ? QStringLiteral("animations-motion-editor-without-name.png")
                                                : QStringLiteral("animations-motion-editor-with-name.png");
            QVERIFY(window->grabWindow().save(renderDir + QLatin1Char('/') + file));
        }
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

            QQuickItem* openRow = nullptr;
            QTRY_VERIFY((openRow = findVisualChild(page, QStringLiteral("animationEventRow_window.appearance.open")))
                        != nullptr);
            QQuickItem* parentGroup = nullptr;
            QTRY_VERIFY((parentGroup = findVisualChild(page, QStringLiteral("animationEventGroup_window.appearance")))
                        != nullptr);
            QVERIFY(parentGroup->height() > 0);
            QCOMPARE(parentGroup->property("text").toString(), QStringLiteral("All windows"));

            // Each row starts closed. A search for the event opens its row.
            QCOMPARE(openRow->property("expanded").toBool(), false);
            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("window.appearance.open")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("window.appearance.open")))));
            QTRY_COMPARE(openRow->property("expanded").toBool(), true);

            // Revealing an anchor on another tab switches to that tab and builds its row.
            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("desktop.switch")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("desktop.switch")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("workspaces"));
            QQuickItem* workspaceRow = nullptr;
            QTRY_VERIFY((workspaceRow = findVisualChild(page, QStringLiteral("animationEventRow_desktop.switch")))
                        != nullptr);
            QCOMPARE(workspaceRow->property("text").toString(), QStringLiteral("Workspace changes"));

            // Switch through the remaining tabs and verify their new event names.
            bool switched = false;
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("osds"))));
            QVERIFY(switched);
            QQuickItem* osdPopRow = nullptr;
            QTRY_VERIFY((osdPopRow = findVisualChild(page, QStringLiteral("animationEventRow_osd.pop"))) != nullptr);
            QCOMPARE(osdPopRow->property("text").toString(), QStringLiteral("Shown again"));

            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("shell"))));
            QVERIFY(switched);
            QQuickItem* shellShowRow = nullptr;
            QTRY_VERIFY(
                (shellShowRow = findVisualChild(page, QStringLiteral("animationEventRow_shell.appletPopup.show")))
                != nullptr);
            QCOMPARE(shellShowRow->property("text").toString(), QStringLiteral("Bar popup shown"));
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

            QQuickItem* layoutSwitchRow = nullptr;
            QTRY_VERIFY((layoutSwitchRow =
                             findVisualChild(page, QStringLiteral("animationEventRow_window.movement.layoutSwitch")))
                        != nullptr);
            QCOMPARE(layoutSwitchRow->property("text").toString(), QStringLiteral("New layout"));

            // Reveal Dragging, Scrolling, and Layout editor tabs via anchors.
            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("window.movement.move")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("window.movement.move")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("dragging"));
            QQuickItem* dragGroup = nullptr;
            QTRY_VERIFY((dragGroup = findVisualChild(page, QStringLiteral("animationEventGroup_window.movement.move")))
                        != nullptr);
            QCOMPARE(dragGroup->property("text").toString(), QStringLiteral("Dragged windows"));

            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("scrolling.view")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("scrolling.view")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("scrolling"));
            QQuickItem* stripRow = nullptr;
            QTRY_VERIFY((stripRow = findVisualChild(page, QStringLiteral("animationEventRow_scrolling.view")))
                        != nullptr);
            QCOMPARE(stripRow->property("text").toString(), QStringLiteral("Strip moves"));

            QTRY_VERIFY(page->property("_searchAnchors").toMap().contains(QStringLiteral("editor.snapIn")));
            QVERIFY(QMetaObject::invokeMethod(page, "revealAnchor",
                                              Q_ARG(QVariant, QVariant(QStringLiteral("editor.snapIn")))));
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("layout-editor"));
            QQuickItem* editorRow = nullptr;
            QTRY_VERIFY((editorRow = findVisualChild(page, QStringLiteral("animationEventRow_editor.snapIn")))
                        != nullptr);
            QCOMPARE(editorRow->property("text").toString(), QStringLiteral("Fill into a zone"));
            QTest::qWait(20);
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
            QQuickItem* cursorClickRow = nullptr;
            QTRY_VERIFY((cursorClickRow = findVisualChild(page, QStringLiteral("animationEventRow_cursor.click")))
                        != nullptr);
            auto* contentItem = page->property("contentItem").value<QQuickItem*>();
            QVERIFY(contentItem != nullptr);
            // The search opens the row, and then scrolls to it.
            QTRY_VERIFY(cursorClickRow->property("expanded").toBool());
            const auto rowTop = [&]() {
                return cursorClickRow->mapToItem(contentItem, QPointF(0.0, 0.0)).y();
            };
            const auto viewTop = [&]() {
                return page->property("contentY").toReal();
            };
            QTRY_VERIFY2(viewTop() > 0.0 && rowTop() >= viewTop() - 1.0
                             && rowTop() + cursorClickRow->height() <= viewTop() + page->height() + 1.0,
                         qPrintable(QStringLiteral("cursor.click at %1, height %2, outside the view from %3, height %4")
                                        .arg(rowTop())
                                        .arg(cursorClickRow->height())
                                        .arg(viewTop())
                                        .arg(page->height())));

            // Deeply scroll the tall Controls tab, then switch to the shorter Dragging tab ->
            // contentY resets within bounds and the Dragging group builds and is visible.
            for (QQuickItem* row : eventRows(page)) {
                row->setProperty("expanded", true);
            }
            QTRY_VERIFY(page->property("contentHeight").toReal() >= 3000.0 + page->height());
            page->setProperty("contentY", 3000.0);
            QTRY_VERIFY(page->property("contentY").toReal() >= 2500.0);
            bool switched = false;
            QVERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("dragging"))));
            QVERIFY(switched);
            QTRY_COMPARE(tabSlot->property("currentTabId").toString(), QStringLiteral("dragging"));
            QQuickItem* dragGroup = nullptr;
            QTRY_VERIFY((dragGroup = findVisualChild(page, QStringLiteral("animationEventGroup_window.movement.move")))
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

    /// The closed row tells what the event plays. Each own value has a reset button, which gives the value of the group
    /// back.
    void eventRow_showsEditsAndResetsItsOwnValues()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QString pageId = QStringLiteral("animations-transitions");
        QObject* shaders = partOf(h, pageId, "shaders");
        QVERIFY(shaders != nullptr);
        const auto stored = [shaders](const char* method, const QString& path) {
            QVariantMap profile;
            QMetaObject::invokeMethod(shaders, method, Q_RETURN_ARG(QVariantMap, profile), Q_ARG(QString, path));
            return profile;
        };
        const QString group = QStringLiteral("window.appearance");
        const QString open = QStringLiteral("window.appearance.open");
        const auto cleanup = qScopeGuard([&]() {
            const QStringList paths{group, open};
            QMetaObject::invokeMethod(shaders, "clearOverridesUnder", Q_ARG(QStringList, paths));
            QMetaObject::invokeMethod(shaders, "clearShaderOverrideOnPaths", Q_ARG(QStringList, paths));
        });

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app, true);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));

        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = findVisualChild(page, QStringLiteral("animationEventRow_") + open)) != nullptr);
        const auto summary = [&]() {
            return row->property("summary").toString();
        };
        const QString same = QStringLiteral("Same as all windows");
        QTRY_COMPARE(summary(), same);
        QVERIFY2(findVisualChild(row, QStringLiteral("eventCurveRow")) == nullptr, "a closed row built its settings");

        row->setProperty("expanded", true);
        QQuickItem* curve = nullptr;
        QTRY_VERIFY((curve = findVisualChild(row, QStringLiteral("eventCurveRow"))) != nullptr);
        QQuickItem* type = findVisualChild(row, QStringLiteral("eventCurveType"));
        QQuickItem* durationRow = findVisualChild(row, QStringLiteral("eventDurationRow"));
        QQuickItem* duration = findVisualChild(row, QStringLiteral("eventDuration"));
        QQuickItem* packRow = findVisualChild(row, QStringLiteral("eventPackRow"));
        QQuickItem* pack = findVisualChild(row, QStringLiteral("eventPack"));
        QVERIFY(type && durationRow && duration && packRow && pack);
        for (QQuickItem* setting : {curve, durationRow, packRow}) {
            QVERIFY(!setting->property("modified").toBool());
        }

        // The row follows the group.
        int written = -1;
        QVERIFY(QMetaObject::invokeMethod(
            shaders, "setOverrideMergedOnPaths", Q_RETURN_ARG(int, written), Q_ARG(QStringList, QStringList{group}),
            Q_ARG(QVariantMap, (QVariantMap{{QStringLiteral("duration"), 320}})), Q_ARG(QVariant, QVariant())));
        QCOMPARE(written, 1);
        QTRY_COMPARE(duration->property("value").toInt(), 320);
        QCOMPARE(summary(), same);

        // An own duration.
        QVERIFY(duration->setProperty("value", 240));
        QVERIFY(QMetaObject::invokeMethod(duration, "moved"));
        QCOMPARE(stored("rawProfile", open).value(QStringLiteral("duration")).toInt(), 240);
        QTRY_VERIFY(durationRow->property("modified").toBool());
        QVERIFY(!curve->property("modified").toBool());
        QVERIFY2(summary().contains(QStringLiteral(", 240 ms, ")), qPrintable(summary()));
        QVERIFY(QMetaObject::invokeMethod(durationRow, "reset"));
        QTRY_COMPARE(summary(), same);
        QCOMPARE(duration->property("value").toInt(), 320);
        QVERIFY(stored("rawProfile", open).isEmpty());

        // A spring has no duration.
        QVERIFY(QMetaObject::invokeMethod(type, "activated", Q_ARG(int, 1)));
        QTRY_VERIFY(curve->property("modified").toBool());
        QVERIFY(!durationRow->isVisible());
        QVERIFY2(!summary().contains(QStringLiteral(" ms")), qPrintable(summary()));
        QVERIFY(QMetaObject::invokeMethod(curve, "reset"));
        QTRY_COMPARE(summary(), same);
        QVERIFY(durationRow->isVisible());

        // A pack, and "None", which is a value of its own too.
        QVERIFY(pack->property("count").toInt() > 1);
        QVERIFY(QMetaObject::invokeMethod(pack, "activated", Q_ARG(int, 1)));
        QTRY_VERIFY(packRow->property("modified").toBool());
        const QString packId = stored("rawShaderProfile", open).value(QStringLiteral("effectId")).toString();
        QVERIFY(!packId.isEmpty());
        QTRY_COMPARE(pack->property("currentIndex").toInt(), 1);
        QVERIFY2(summary().endsWith(QStringLiteral(", ") + pack->property("currentText").toString()),
                 qPrintable(summary()));
        QVERIFY(QMetaObject::invokeMethod(pack, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(stored("rawShaderProfile", open).value(QStringLiteral("effectId")).toString(), QString());
        QVERIFY(packRow->property("modified").toBool());
        QVERIFY2(summary().endsWith(QStringLiteral(", None")), qPrintable(summary()));
        QVERIFY(QMetaObject::invokeMethod(packRow, "reset"));
        QTRY_COMPARE(summary(), same);
        QVERIFY(stored("rawShaderProfile", open).isEmpty());

        // The dialog of the curve opens from the row.
        QQuickItem* customize = findVisualChild(row, QStringLiteral("eventCustomizeCurve"));
        QVERIFY(customize != nullptr);
        QVERIFY(QMetaObject::invokeMethod(customize, "clicked"));
        QObject* dialog = nullptr;
        QTRY_VERIFY((dialog = row->findChild<QObject*>(QStringLiteral("curveDialog"))) != nullptr);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));

        // An event without a shader pack has no row for it.
        bool switched = false;
        QQmlEngine motionEngine;
        const QString motionId = QStringLiteral("animations-motion");
        std::unique_ptr<QObject> motionWin =
            createWindowHost(motionEngine, h.qmlSource(motionId), h.controller(motionId), &h.app, true);
        QVERIFY(waitReady(motionWin.get(), window, page));
        QTRY_VERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("layout-editor")))
                    && switched);
        QQuickItem* editorRow = nullptr;
        QTRY_VERIFY((editorRow = findVisualChild(page, QStringLiteral("animationEventRow_editor.snapIn"))) != nullptr);
        editorRow->setProperty("expanded", true);
        QQuickItem* editorPack = nullptr;
        QTRY_VERIFY((editorPack = findVisualChild(editorRow, QStringLiteral("eventPackRow"))) != nullptr);
        QVERIFY(!editorPack->isVisible());
    }

    /// "Same as …" is only for an event that plays the same as its group. Some events have a built-in pack, and a
    /// stored value of a level without a row changes an event too.
    void eventRow_saysSameOnlyWhenTheEventPlaysTheSame()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QString pageId = QStringLiteral("animations-transitions");
        QObject* shaders = partOf(h, pageId, "shaders");
        QVERIFY(shaders != nullptr);
        const QString popup = QStringLiteral("popup");
        const QString selector = QStringLiteral("popup.zoneSelector");
        const auto cleanup = qScopeGuard([&]() {
            const QStringList paths{popup, selector};
            QMetaObject::invokeMethod(shaders, "clearOverridesUnder", Q_ARG(QStringList, paths));
            QMetaObject::invokeMethod(shaders, "clearShaderOverrideOnPaths", Q_ARG(QStringList, paths));
        });

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app, true);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        bool switched = false;
        QTRY_VERIFY(QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched),
                                              Q_ARG(QString, QStringLiteral("overlays")))
                    && switched);
        QQuickItem* picker = nullptr;
        QQuickItem* drag = nullptr;
        QTRY_VERIFY((picker = findVisualChild(page, QStringLiteral("animationEventRow_popup.layoutPicker.show")))
                    != nullptr);
        QTRY_VERIFY((drag = findVisualChild(page, QStringLiteral("animationEventRow_popup.zoneSelector.show")))
                    != nullptr);
        const QString same = QStringLiteral("Same as all overlays");

        // The group has no pack, and the event fades.
        QTRY_VERIFY(!picker->property("summary").toString().isEmpty());
        QVERIFY2(picker->property("summary").toString() != same, qPrintable(picker->property("summary").toString()));
        QVERIFY(!picker->property("own").toBool());

        int written = -1;
        QVERIFY(QMetaObject::invokeMethod(shaders, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{popup}),
                                          Q_ARG(QString, QStringLiteral("fade")), Q_ARG(QVariantMap, QVariantMap{})));
        QCOMPARE(written, 1);
        QTRY_COMPARE(picker->property("summary").toString(), same);
        QTRY_COMPARE(drag->property("summary").toString(), same);

        QVERIFY(QMetaObject::invokeMethod(
            shaders, "setOverrideMergedOnPaths", Q_RETURN_ARG(int, written), Q_ARG(QStringList, QStringList{selector}),
            Q_ARG(QVariantMap, (QVariantMap{{QStringLiteral("duration"), 470}})), Q_ARG(QVariant, QVariant())));
        QCOMPARE(written, 1);
        QTRY_VERIFY2(drag->property("summary").toString().contains(QStringLiteral(", 470 ms, ")),
                     qPrintable(drag->property("summary").toString()));
        QVERIFY(!drag->property("own").toBool());
        QCOMPARE(picker->property("summary").toString(), same);
    }

    /// Each stored value of an event has a control that removes it, also when the row does not show the value.
    void eventRow_resetsParametersAndPresetsOfAFollowedPack()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QString pageId = QStringLiteral("animations-transitions");
        QObject* shaders = partOf(h, pageId, "shaders");
        QVERIFY(shaders != nullptr);
        const QString group = QStringLiteral("window.appearance");
        const QString open = QStringLiteral("window.appearance.open");
        const QString grain = QStringLiteral("grain");
        const QString softness = QStringLiteral("softness");
        const auto stored = [&]() {
            QVariantMap profile;
            QMetaObject::invokeMethod(shaders, "rawShaderProfile", Q_RETURN_ARG(QVariantMap, profile),
                                      Q_ARG(QString, open));
            return profile;
        };
        const auto setPack = [&](const QString& pack, const QVariantMap& values) {
            int written = -1;
            return QMetaObject::invokeMethod(shaders, "setShaderOverrideOnPaths", Q_RETURN_ARG(int, written),
                                             Q_ARG(QStringList, QStringList{group}), Q_ARG(QString, pack),
                                             Q_ARG(QVariantMap, values))
                && written == 1;
        };
        const auto setParameters = [&](const QVariantMap& values) {
            int written = -1;
            return QMetaObject::invokeMethod(shaders, "setShaderParametersOnPaths", Q_RETURN_ARG(int, written),
                                             Q_ARG(QStringList, QStringList{open}), Q_ARG(QVariantMap, values))
                && written == 1;
        };
        const auto cleanup = qScopeGuard([&]() {
            QMetaObject::invokeMethod(shaders, "clearShaderOverrideOnPaths",
                                      Q_ARG(QStringList, (QStringList{group, open})));
        });
        QVERIFY(setPack(QStringLiteral("dissolve"), {{grain, 0.1}, {softness, 0.2}}));
        QVERIFY(setParameters({{grain, 0.2}, {softness, 0.3}}));

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app, true);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = findVisualChild(page, QStringLiteral("animationEventRow_") + open)) != nullptr);
        row->setProperty("expanded", true);
        QQuickItem* packRow = nullptr;
        QTRY_VERIFY((packRow = findVisualChild(row, QStringLiteral("eventPackRow"))) != nullptr);
        QVERIFY(!packRow->property("modified").toBool());
        QQuickItem* slider = nullptr;
        QTRY_VERIFY((slider = findVisualChild(row, QStringLiteral("paramRow_") + grain)) != nullptr);
        QVERIFY2(slider->property("accessibleName").toString().endsWith(QStringLiteral(", Opened")),
                 qPrintable(slider->property("accessibleName").toString()));

        // A reset keeps the locked value, and the other one is that of the group again.
        QVERIFY(QMetaObject::invokeMethod(slider, "lockToggled"));
        QQuickItem* resetAll = findVisualChild(row, QStringLiteral("resetParamsButton"));
        QVERIFY(resetAll != nullptr);
        QVERIFY(QMetaObject::invokeMethod(resetAll, "clicked"));
        QTRY_COMPARE(stored().value(QStringLiteral("parameters")).toMap(),
                     (QVariantMap{{grain, 0.2}, {softness, 0.2}}));
        QVERIFY(QMetaObject::invokeMethod(slider, "lockToggled"));
        QVERIFY(QMetaObject::invokeMethod(resetAll, "clicked"));
        QTRY_VERIFY(stored().isEmpty());

        // The map of the event has no softness, so the event plays the default of the pack, and not the value of the
        // group. The reset button gives the value of the group.
        QVERIFY(setParameters({{grain, 0.2}}));
        QQuickItem* softnessRow = findVisualChild(row, QStringLiteral("paramRow_") + softness);
        QQuickItem* softnessSlider = findVisualChild(row, QStringLiteral("paramSlider_") + softness);
        QVERIFY(softnessRow && softnessSlider);
        QTRY_COMPARE(softnessSlider->property("value").toDouble(), 0.1);
        QTRY_VERIFY(softnessRow->property("modified").toBool());
        QVERIFY(QMetaObject::invokeMethod(softnessRow, "reset"));
        QTRY_COMPARE(softnessSlider->property("value").toDouble(), 0.2);
        QCOMPARE(stored().value(QStringLiteral("parameters")).toMap(), (QVariantMap{{grain, 0.2}, {softness, 0.2}}));

        // The group has no pack any more, and the event still has values for it.
        QVERIFY(setParameters({{grain, 0.2}}));
        QVERIFY(setPack(QString(), {}));
        QTRY_VERIFY(packRow->property("modified").toBool());
        QVERIFY(QMetaObject::invokeMethod(packRow, "reset"));
        QTRY_VERIFY(stored().isEmpty());
        QTRY_VERIFY(!packRow->property("modified").toBool());

        // "None" as the preset of the event stops the preset of the group.
        QVERIFY(setPack(QStringLiteral("dissolve"), {}));
        int written = -1;
        QVERIFY(QMetaObject::invokeMethod(shaders, "setShaderPresetOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{group}),
                                          Q_ARG(QString, QStringLiteral("rough"))));
        QVERIFY(QMetaObject::invokeMethod(shaders, "setShaderPresetOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{open}), Q_ARG(QString, QString()),
                                          Q_ARG(bool, true)));
        QVERIFY2(stored().contains(QStringLiteral("presetId")), "the event stores no preset of its own");
        QTRY_VERIFY(packRow->property("modified").toBool());
        QVERIFY(QMetaObject::invokeMethod(packRow, "reset"));
        QTRY_VERIFY(stored().isEmpty());

        // The event follows the preset of the group. The delete of that preset stores nothing for the event.
        QVERIFY(QMetaObject::invokeMethod(row->property("event").value<QObject*>(), "dropDeletedPreset",
                                          Q_ARG(QString, QStringLiteral("rough"))));
        QVERIFY(stored().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(shaders, "setShaderPresetOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{open}),
                                          Q_ARG(QString, QStringLiteral("rough"))));
        QTRY_VERIFY(packRow->property("modified").toBool());
        QVERIFY(QMetaObject::invokeMethod(row->property("event").value<QObject*>(), "dropDeletedPreset",
                                          Q_ARG(QString, QStringLiteral("rough"))));
        QTRY_VERIFY(stored().isEmpty());

        // In a group of events, only the event that stores the preset loses it.
        QObject* state = row->property("event").value<QObject*>();
        const QString close = QStringLiteral("window.appearance.close");
        QVERIFY(state->setProperty("mirrorPaths", QVariantList{close}));
        QVERIFY(QMetaObject::invokeMethod(shaders, "setShaderPresetOnPaths", Q_RETURN_ARG(int, written),
                                          Q_ARG(QStringList, QStringList{close}),
                                          Q_ARG(QString, QStringLiteral("rough"))));
        QCOMPARE(written, 1);
        QVERIFY(QMetaObject::invokeMethod(state, "dropDeletedPreset", Q_ARG(QString, QStringLiteral("rough"))));
        QVariantMap mirror;
        QVERIFY(QMetaObject::invokeMethod(shaders, "rawShaderProfile", Q_RETURN_ARG(QVariantMap, mirror),
                                          Q_ARG(QString, close)));
        QVERIFY(mirror.isEmpty());
        QVERIFY(stored().isEmpty());
        QVERIFY(state->setProperty("mirrorPaths", QVariantList{}));

        // The user picks the pack that shows already. The event still follows the group.
        QQuickItem* pack = findVisualChild(row, QStringLiteral("eventPack"));
        QVERIFY(pack != nullptr);
        QTRY_VERIFY(pack->property("currentIndex").toInt() > 0);
        QVERIFY(QMetaObject::invokeMethod(pack, "activated", Q_ARG(int, pack->property("currentIndex").toInt())));
        QVERIFY(stored().isEmpty());

        // The pack of the group has no parameters, so no other row shows the values of the event.
        QVERIFY(setParameters({{grain, 0.2}}));
        QVERIFY(setPack(QStringLiteral("fly-in"), {}));
        QTRY_VERIFY(packRow->property("modified").toBool());
        QVERIFY(QMetaObject::invokeMethod(packRow, "reset"));
        QTRY_VERIFY(stored().isEmpty());
    }

    /// An animation set can give an event values that only the General page has controls for. They show in the open row
    /// while the event has them, and each has a reset.
    void eventRow_resetsTheTimingValuesOfASet()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QString pageId = QStringLiteral("animations-transitions");
        QObject* shaders = partOf(h, pageId, "shaders");
        QVERIFY(shaders != nullptr);
        const QString open = QStringLiteral("window.appearance.open");
        const auto setFields = [&](const QVariantMap& fields) {
            int written = -1;
            return QMetaObject::invokeMethod(shaders, "setOverrideMergedOnPaths", Q_RETURN_ARG(int, written),
                                             Q_ARG(QStringList, QStringList{open}), Q_ARG(QVariantMap, fields),
                                             Q_ARG(QVariant, QVariant()))
                && written == 1;
        };
        const auto cleanup = qScopeGuard([&]() {
            QMetaObject::invokeMethod(shaders, "clearOverridesUnder", Q_ARG(QStringList, QStringList{open}));
        });

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app, true);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = findVisualChild(page, QStringLiteral("animationEventRow_") + open)) != nullptr);
        row->setProperty("expanded", true);
        QQuickItem* sequence = nullptr;
        QTRY_VERIFY((sequence = findVisualChild(row, QStringLiteral("eventSequenceRow"))) != nullptr);
        QQuickItem* stagger = findVisualChild(row, QStringLiteral("eventStaggerRow"));
        QQuickItem* curve = findVisualChild(row, QStringLiteral("eventCurveRow"));
        QVERIFY(stagger && curve);
        QVERIFY(!sequence->isVisible() && !stagger->isVisible() && !row->property("own").toBool());

        QVERIFY(setFields({{QStringLiteral("sequenceMode"), 1},
                           {QStringLiteral("staggerInterval"), 70},
                           {QStringLiteral("minDistance"), 42},
                           {QStringLiteral("presetName"), QStringLiteral("Calm")}}));
        QTRY_VERIFY(row->property("own").toBool());
        QTRY_VERIFY(sequence->isVisible() && stagger->isVisible());
        QVERIFY(row->property("summary").toString() != QStringLiteral("Same as all windows"));
        for (QQuickItem* setting : {sequence, stagger, curve}) {
            QVERIFY(setting->property("modified").toBool());
            QVERIFY(QMetaObject::invokeMethod(setting, "reset"));
            QTRY_VERIFY(!setting->property("modified").toBool());
        }
        QTRY_VERIFY(!row->property("own").toBool());
        QVariantMap left;
        QVERIFY(
            QMetaObject::invokeMethod(shaders, "rawProfile", Q_RETURN_ARG(QVariantMap, left), Q_ARG(QString, open)));
        QVERIFY(left.isEmpty());
        QCOMPARE(row->property("summary").toString(), QStringLiteral("Same as all windows"));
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

        // 1. Each tab of Transitions and Motion with closed rows, and the first tab also with open rows, with the open
        // list of packs and with the dialog of the curve.
        for (const bool dark : {true, false}) {
            const QString scheme = dark ? QStringLiteral("-dark.png") : QStringLiteral("-light.png");
            for (const QString& pageId :
                 {QStringLiteral("animations-transitions"), QStringLiteral("animations-motion")}) {
                std::unique_ptr<QObject> winObj =
                    createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app, dark, 1300, 1000);
                QVERIFY(winObj != nullptr);
                QQuickWindow* window = nullptr;
                QQuickItem* page = nullptr;
                QVERIFY(waitReady(winObj.get(), window, page));
                QQuickItem* tabSlot = nullptr;
                QTRY_VERIFY((tabSlot = findVisualChild(page,
                                                       pageId.endsWith(QLatin1String("motion"))
                                                           ? QStringLiteral("animationsMotionTabSlot")
                                                           : QStringLiteral("animationsTransitionsTabSlot")))
                            != nullptr);
                const QStringList tabs = pageId.endsWith(QLatin1String("motion"))
                    ? QStringList{QStringLiteral("dragging"),      QStringLiteral("scrolling"),
                                  QStringLiteral("side-panels"),   QStringLiteral("controls"),
                                  QStringLiteral("layout-editor"), QStringLiteral("windows")}
                    : QStringList{QStringLiteral("osds"), QStringLiteral("overlays"), QStringLiteral("workspaces"),
                                  QStringLiteral("shell"), QStringLiteral("windows")};
                for (const QString& tab : tabs) {
                    bool switched = false;
                    QVERIFY2(
                        QMetaObject::invokeMethod(page, "selectTab", Q_RETURN_ARG(bool, switched), Q_ARG(QString, tab))
                            && switched,
                        qPrintable(tab));
                    // The tab "Dragging" has one event, which its group shows.
                    QTRY_VERIFY2(tab == QLatin1String("dragging") || !eventRows(page).isEmpty(), qPrintable(tab));
                    saveShot(window, pageId + QLatin1Char('-') + tab + scheme, dark);
                }

                for (QQuickItem* row : eventRows(page)) {
                    row->setProperty("expanded", true);
                }
                window->setHeight(3200);
                QTest::qWait(200);
                saveShot(window, pageId + QStringLiteral("-windows-open") + scheme, dark);
                window->setHeight(1000);

                if (pageId.endsWith(QLatin1String("motion"))) {
                    continue;
                }

                // The values that only an animation set gives to an event.
                QObject* timing = partOf(h, pageId, "shaders");
                QVERIFY(timing != nullptr);
                const QStringList opened{QStringLiteral("window.appearance.open")};
                const QStringList setFields{QStringLiteral("sequenceMode"), QStringLiteral("staggerInterval")};
                QVERIFY(QMetaObject::invokeMethod(
                    timing, "setOverrideMergedOnPaths", Q_ARG(QStringList, opened),
                    Q_ARG(QVariantMap, (QVariantMap{{setFields.at(0), 1}, {setFields.at(1), 70}})),
                    Q_ARG(QVariant, QVariant())));
                saveShot(window, pageId + QStringLiteral("-set-timing") + scheme, dark);
                QVERIFY(QMetaObject::invokeMethod(timing, "clearFieldsOnPaths", Q_ARG(QStringList, opened),
                                                  Q_ARG(QStringList, setFields)));

                QQuickItem* group = findVisualChild(page, QStringLiteral("animationEventGroup_window.appearance"));
                QVERIFY(group != nullptr);
                QQuickItem* pack = findVisualChild(group, QStringLiteral("eventPack"));
                QVERIFY(pack != nullptr);
                auto* popup = pack->property("popup").value<QObject*>();
                QVERIFY(popup != nullptr);
                QVERIFY(QMetaObject::invokeMethod(popup, "open"));
                saveShot(window, pageId + QStringLiteral("-packs") + scheme, dark);
                QVERIFY(QMetaObject::invokeMethod(popup, "close"));
                QTRY_VERIFY(!popup->property("visible").toBool());
                QQuickItem* customize = findVisualChild(group, QStringLiteral("eventCustomizeCurve"));
                QVERIFY(customize != nullptr);
                QVERIFY(QMetaObject::invokeMethod(customize, "clicked"));
                QTest::qWait(150);
                saveShot(window, pageId + QStringLiteral("-curve") + scheme, dark);
            }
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
