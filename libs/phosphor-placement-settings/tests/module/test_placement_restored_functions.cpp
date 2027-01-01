// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Functions that the pages had before their move to Phosphor.Design, on the
// pages that a host loads from `placement.so`:
//   * the pictures of the layouts in the quick shortcuts and in the algorithm
//     picker
//   * the text during the capture of a trigger, and the refusal of a mouse
//     button that a trigger cannot have
//   * the size of the sample text in the two font dialogs
//   * the mark of the primary monitor in the list of the screens

#include "helpers/ModuleHarness.h"

#include <PhosphorControl/PageController.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantMap>

#include <memory>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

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

/// A tooltip or a popup is no child item, so the search follows the items and
/// the objects of each item.
QObject* findPopup(QQuickItem* node, const QString& objectName)
{
    if (node == nullptr) {
        return nullptr;
    }
    const auto objects = node->children();
    for (QObject* object : objects) {
        if (object->objectName() == objectName) {
            return object;
        }
    }
    const auto items = node->childItems();
    for (QQuickItem* child : items) {
        if (QObject* found = findPopup(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

int countPreviews(QQuickItem* node)
{
    int count = QByteArray(node->metaObject()->className()).startsWith("LayoutPreview") ? 1 : 0;
    const auto children = node->childItems();
    for (QQuickItem* child : children) {
        count += countPreviews(child);
    }
    return count;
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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/RestoredFunctionsHostWindow.qml")));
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

class TestPlacementRestoredFunctions : public QObject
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

        for (const auto& pair :
             {QPair<QString, QString>{QStringLiteral("algorithms"), QStringLiteral("*.luau")},
              QPair<QString, QString>{QStringLiteral("layouts"), QStringLiteral("*.json")},
              QPair<QString, QString>{QStringLiteral("scrolling-templates"), QStringLiteral("*.json")}}) {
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

    void thePickersShowThePicturesOfTheLayouts_data()
    {
        QTest::addColumn<QString>("pageId");
        QTest::addColumn<QString>("containerName");
        QTest::addColumn<QString>("comboName");
        QTest::newRow("snapping quick shortcuts")
            << QStringLiteral("shortcuts") << QStringLiteral("snappingQuickLayoutSlotsCard")
            << QStringLiteral("quickSlotCombo_1");
        QTest::newRow("tiling quick shortcuts")
            << QStringLiteral("shortcuts") << QStringLiteral("tilingQuickLayoutSlotsCard")
            << QStringLiteral("quickSlotCombo_1");
        QTest::newRow("scrolling quick shortcuts")
            << QStringLiteral("shortcuts") << QStringLiteral("scrollingQuickLayoutSlotsCard")
            << QStringLiteral("quickSlotCombo_1");
        QTest::newRow("tiling algorithm")
            << QStringLiteral("tiling-algorithm") << QString() << QStringLiteral("algorithmCombo");
    }

    void thePickersShowThePicturesOfTheLayouts()
    {
        QFETCH(QString, pageId);
        QFETCH(QString, containerName);
        QFETCH(QString, comboName);
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        std::unique_ptr<QObject> host = createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app);
        QVERIFY(host != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(host.get(), window, page));

        QQuickItem* scopeItem = containerName.isEmpty() ? page : findVisualChild(page, containerName);
        QVERIFY(scopeItem != nullptr);
        QQuickItem* combo = findVisualChild(scopeItem, comboName);
        QVERIFY(combo != nullptr);
        QTRY_VERIFY(combo->property("count").toInt() > 1);
        auto* popup = combo->property("popup").value<QObject*>();
        QVERIFY(popup != nullptr);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        auto* content = popup->property("contentItem").value<QQuickItem*>();
        QVERIFY(content != nullptr);
        QTRY_VERIFY(countPreviews(content) > 0);
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    }

    void aCaptureSaysWhatItTakes_data()
    {
        QTest::addColumn<QString>("pageId");
        QTest::addColumn<QString>("listName");
        QTest::newRow("drag") << QStringLiteral("snapping-simple") << QStringLiteral("dragTriggerList");
        QTest::newRow("zone span") << QStringLiteral("snapping-simple") << QStringLiteral("zoneSpanTriggerList");
        QTest::newRow("snap assist") << QStringLiteral("snapping-window-behavior")
                                     << QStringLiteral("snapAssistTriggerList");
        QTest::newRow("tiling") << QStringLiteral("tiling-behavior") << QStringLiteral("reinsertTriggerList");
        QTest::newRow("scrolling") << QStringLiteral("scrolling-window") << QStringLiteral("scrollingDragTriggerList");
        QTest::newRow("wheel") << QStringLiteral("scrolling-window") << QStringLiteral("wheelFocusTriggersList");
    }

    void aCaptureSaysWhatItTakes()
    {
        QFETCH(QString, pageId);
        QFETCH(QString, listName);
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        std::unique_ptr<QObject> host = createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app);
        QVERIFY(host != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(host.get(), window, page));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QQuickItem* list = findVisualChild(page, listName);
        QVERIFY(list != nullptr);
        QObject* tip = findPopup(list, QStringLiteral("triggerCaptureTip"));
        QObject* refusal = findPopup(list, QStringLiteral("triggerCaptureRefusal"));
        QVERIFY(tip != nullptr);
        QVERIFY(refusal != nullptr);
        QVERIFY(!tip->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(list, "addRequested"));
        QTRY_VERIFY(list->property("capturing").toInt() >= 0);
        QTRY_VERIFY(tip->property("visible").toBool());
        QCOMPARE(tip->property("text").toString(),
                 QStringLiteral("Press modifier(s) or a mouse button. Escape to cancel."));

        // Escape ends the capture while the instruction shows.
        QTest::qWait(50);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(list->property("capturing").toInt(), -1);
        QTRY_VERIFY(!tip->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(list, "addRequested"));
        QTRY_VERIFY(list->property("capturing").toInt() >= 0);
        QTRY_VERIFY(tip->property("visible").toBool());

        // ExtraButton6 is the first button that a trigger cannot have.
        const QPoint at(window->width() / 2, window->height() / 2);
        QTest::qWait(50);
        QTest::mouseClick(window, Qt::ExtraButton6, {}, at);
        QTRY_VERIFY(refusal->property("visible").toBool());
        QVERIFY(list->property("capturing").toInt() >= 0);
        QTRY_VERIFY(!tip->property("visible").toBool());

        auto* refusalItem = refusal->property("contentItem").value<QQuickItem*>();
        QVERIFY(refusalItem != nullptr);
        QVERIFY(refusalItem->mapToScene(QPointF(refusalItem->width(), 0)).x()
                <= list->mapToScene(QPointF(list->width(), 0)).x() + 0.5);

        // The capture goes on, and Escape ends it together with the message.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(list->property("capturing").toInt(), -1);
        QTRY_VERIFY(!refusal->property("visible").toBool());
        QTRY_VERIFY(!tip->property("visible").toBool());
    }

    void theSampleOfTheFontDialogHasASize_data()
    {
        QTest::addColumn<QString>("pageId");
        QTest::addColumn<QString>("prefix");
        QTest::addColumn<QString>("buttonName");
        QTest::newRow("zone labels") << QStringLiteral("overlays-appearance") << QStringLiteral("overlayFont")
                                     << QStringLiteral("labelFontButton");
        QTest::newRow("tab labels") << QStringLiteral("scrolling-tabs") << QStringLiteral("tabFont")
                                    << QStringLiteral("tabIndicatorFontButton");
    }

    void theSampleOfTheFontDialogHasASize()
    {
        QFETCH(QString, pageId);
        QFETCH(QString, prefix);
        QFETCH(QString, buttonName);
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        std::unique_ptr<QObject> host = createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app);
        QVERIFY(host != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(host.get(), window, page));

        QQuickItem* button = findVisualChild(page, buttonName);
        QVERIFY(button != nullptr);
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QObject* popup = findPopup(page, prefix + QStringLiteral("PickerPopup"));
        QVERIFY(popup != nullptr);
        QTRY_VERIFY(popup->property("opened").toBool());
        auto* card = popup->property("contentItem").value<QQuickItem*>();
        QVERIFY(card != nullptr);
        QQuickItem* slider = findVisualChild(card, QStringLiteral("fontPreviewSizeSlider"));
        QQuickItem* sample = findVisualChild(card, prefix + QStringLiteral("PreviewText"));
        QVERIFY(slider != nullptr);
        QVERIFY(sample != nullptr);
        QVERIFY(slider->isVisible());
        slider->setProperty("value", 60);
        QVERIFY(QMetaObject::invokeMethod(slider, "moved"));
        QCOMPARE(sample->property("font").value<QFont>().pixelSize(), 60);
        QVERIFY(card->implicitHeight() <= popup->property("height").toReal() + 0.5);

        // At each height the card fits, and the buttons stay in the window.
        for (const int height : {700, 620, 560, 480}) {
            window->resize(window->width(), height);
            QTRY_COMPARE(page->window()->height(), height);
            QTRY_VERIFY2(card->implicitHeight() <= popup->property("height").toReal() + 0.5,
                         qPrintable(QStringLiteral("%1: %2 in %3")
                                        .arg(height)
                                        .arg(card->implicitHeight())
                                        .arg(popup->property("height").toReal())));
        }
    }

    /// A page that is not in view does not take Ctrl+F from the page in view.
    void ctrlFIgnoresAHiddenPage()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        QQmlComponent comp(&engine);
        comp.setData(QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import org.phosphor.placementsettings
            Window {
                id: win
                width: 400
                height: 300
                visible: true
                property bool second: false
                property alias firstField: a
                property alias secondField: b
                Item {
                    visible: !win.second
                    SearchField { id: a; width: 200 }
                    FindShortcut { field: a }
                }
                Item {
                    visible: win.second
                    SearchField { id: b; width: 200 }
                    FindShortcut { field: b }
                }
            }
        )"),
                     QUrl(QStringLiteral("qrc:/test/FindShortcut.qml")));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));
        std::unique_ptr<QObject> root(comp.create());
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window != nullptr);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(root->property("firstField").value<QQuickItem*>()->hasActiveFocus());
        root->setProperty("second", true);
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(root->property("secondField").value<QQuickItem*>()->hasActiveFocus());
    }

    /// The list of the screens names the primary monitor. The virtual screens
    /// of one monitor share an entry, and any of them can be the primary one.
    void theScreensNameThePrimaryMonitor()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        QQmlComponent comp(&engine);
        comp.setData(QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import org.phosphor.placementsettings
            import "qrc:/qt/qml/org/phosphor/placementsettings/qml/js/ScreenItems.js" as ScreenItems
            Item {
                id: root
                property QtObject scope: QtObject {
                    property var screens: [
                        { "name": "DP-1/left", "connectorName": "DP-1", "displayLabel": "Dell", "isPrimary": false },
                        { "name": "DP-1/right", "connectorName": "DP-1", "displayLabel": "Dell", "isPrimary": true },
                        { "name": "HDMI-1", "connectorName": "HDMI-1", "displayLabel": "LG", "isPrimary": false }
                    ]
                    function physicalScreenId(name) { return name.split("/")[0]; }
                }
                readonly property string connectors: ScreenItems.fromScope(scope, PlacementI18n).map(s => s.id + "=" + s.label).join(", ")
                readonly property string names: ScreenItems.fromScope(scope, PlacementI18n, true).map(s => s.id + "=" + s.label).join(", ")
                readonly property int none: ScreenItems.fromScope(null, PlacementI18n).length
                property alias barText: bar._displayText
                function moveThePrimary() {
                    scope.screens = scope.screens.map(s => Object.assign({}, s, { "isPrimary": s.name === "HDMI-1" }));
                }
                ScreenBar {
                    id: bar
                    screens: ScreenItems.fromScope(root.scope, PlacementI18n)
                    currentScreen: "DP-1"
                }
            }
        )"),
                     QUrl(QStringLiteral("qrc:/test/ScreenItems.qml")));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));
        std::unique_ptr<QObject> root(comp.create());
        QVERIFY(root != nullptr);
        QCOMPARE(root->property("connectors").toString(), QStringLiteral("DP-1=DP-1 · Primary, HDMI-1=HDMI-1"));
        QCOMPARE(root->property("names").toString(), QStringLiteral("DP-1=Dell · Primary, HDMI-1=LG"));
        QCOMPARE(root->property("none").toInt(), 0);
        QCOMPARE(root->property("barText").toString(), QStringLiteral("DP-1 · Primary"));

        // The names follow a change of the primary monitor.
        QVERIFY(QMetaObject::invokeMethod(root.get(), "moveThePrimary"));
        QCOMPARE(root->property("connectors").toString(), QStringLiteral("DP-1=DP-1, HDMI-1=HDMI-1 · Primary"));
        QCOMPARE(root->property("barText").toString(), QStringLiteral("DP-1"));
    }
};

QTEST_MAIN(TestPlacementRestoredFunctions)
#include "test_placement_restored_functions.moc"
