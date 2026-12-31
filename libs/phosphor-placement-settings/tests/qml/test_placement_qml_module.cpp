// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The QML module org.phosphor.placementsettings: what its pages ask of the
// window (PlacementWindow), the shared layout menu of each window
// (LayoutMenus), the aspect-ratio labels, the translations from QML, the
// scoped settings card, the layout thumbnail and the shader preview items.

#include "helpers/KirigamiGuard.h"
#include "qmlsource.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>

#include <memory>

namespace {

std::unique_ptr<QObject> create(QQmlEngine& engine, const QByteArray& qml)
{
    QQmlComponent component(&engine);
    component.setData(qml, QUrl());
    std::unique_ptr<QObject> object(component.create());
    if (!object) {
        qWarning().noquote() << component.errorString();
    }
    return object;
}

QStringList strings(const QVariant& value)
{
    return value.toStringList();
}

} // namespace

class TestPlacementQmlModule : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+")));
    }

    /// A toast goes to the window of the item. A window without the
    /// function takes no toast and no hold, with no error.
    void showToast_goesToTheWindowOfTheItem()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl::fromLocalFile(QStringLiteral(P_TEST_QML_DATA_DIR "/WindowScenario.qml")));
        const std::unique_ptr<QObject> scenario(component.create());
        QVERIFY2(scenario, qPrintable(component.errorString()));
        QMetaObject::invokeMethod(scenario.get(), "toast", Q_ARG(QVariant, QStringLiteral("Saved")));
        auto* const first = scenario->property("first").value<QObject*>();
        QCOMPARE(strings(first->property("notifications")), QStringList{QStringLiteral("Saved")});
        QMetaObject::invokeMethod(scenario.get(), "toastPlain", Q_ARG(QVariant, QStringLiteral("Lost")));
        QCOMPARE(strings(first->property("notifications")), QStringList{QStringLiteral("Saved")});
    }

    /// A hold goes to the window of the item. A second hold of the same
    /// owner replaces the first, and the release goes to the window that took
    /// the hold, also after the item moved to another window.
    void holdHistoryInput_releasesOnTheWindowThatHolds()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl::fromLocalFile(QStringLiteral(P_TEST_QML_DATA_DIR "/WindowScenario.qml")));
        const std::unique_ptr<QObject> scenario(component.create());
        QVERIFY2(scenario, qPrintable(component.errorString()));
        auto* const first = scenario->property("first").value<QObject*>();
        auto* const second = scenario->property("second").value<QObject*>();

        QMetaObject::invokeMethod(scenario.get(), "hold", Q_ARG(QVariant, true));
        QCOMPARE(strings(first->property("events")), QStringList{QStringLiteral("hold:dialog")});
        QMetaObject::invokeMethod(scenario.get(), "hold", Q_ARG(QVariant, true));
        QCOMPARE(strings(first->property("events")),
                 (QStringList{QStringLiteral("hold:dialog"), QStringLiteral("release:dialog"),
                              QStringLiteral("hold:dialog")}));

        QMetaObject::invokeMethod(scenario.get(), "moveToSecond");
        QMetaObject::invokeMethod(scenario.get(), "hold", Q_ARG(QVariant, false));
        QCOMPARE(strings(first->property("events")).last(), QStringLiteral("release:dialog"));
        QVERIFY(strings(second->property("events")).isEmpty());

        // A release with no hold calls no window.
        QMetaObject::invokeMethod(scenario.get(), "hold", Q_ARG(QVariant, false));
        QCOMPARE(strings(first->property("events")).size(), 4);
        QVERIFY(strings(second->property("events")).isEmpty());

        // A new hold goes to the window that the item is in now.
        QMetaObject::invokeMethod(scenario.get(), "hold", Q_ARG(QVariant, true));
        QCOMPARE(strings(second->property("events")), QStringList{QStringLiteral("hold:dialog")});
        QMetaObject::invokeMethod(scenario.get(), "hold", Q_ARG(QVariant, false));
    }

    /// Each window gets one layout menu, which every page of the window
    /// shares, and no window gets no menu.
    void layoutMenus_oneForEachWindow()
    {
        QQmlEngine engine;
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "QtObject {\n"
                                     "    property Window a: Window {}\n"
                                     "    property Window b: Window {}\n"
                                     "    property QtObject part: QtObject {}\n"
                                     "    function menu(w) { return LayoutMenus.contextMenu(w, part, part, part); }\n"
                                     "}\n"));
        QVERIFY(root);
        const auto menu = [&root](const char* window) {
            QVariant result;
            QMetaObject::invokeMethod(root.get(), "menu", Q_RETURN_ARG(QVariant, result),
                                      Q_ARG(QVariant, root->property(window)));
            return result.value<QObject*>();
        };
        QObject* const a = menu("a");
        QVERIFY(a);
        QVERIFY(a->inherits("QQuickMenu"));
        QCOMPARE(menu("a"), a);
        QObject* const b = menu("b");
        QVERIFY(b);
        QVERIFY(b != a);
        QVariant none;
        QMetaObject::invokeMethod(root.get(), "menu", Q_RETURN_ARG(QVariant, none), Q_ARG(QVariant, QVariant()));
        QCOMPARE(none.value<QObject*>(), nullptr);
    }

    /// Pages that bind the menu of their window, as the layout pages do,
    /// share one menu and log no binding loop.
    void layoutMenus_bindingsOfTwoPagesShareTheMenu()
    {
        QQmlEngine engine;
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "Window {\n"
                                     "    property QtObject part: QtObject {}\n"
                                     "    property alias first: first\n"
                                     "    property alias second: second\n"
                                     "    component Page: Item {\n"
                                     "        readonly property QtObject menu: Window.window\n"
                                     "            ? LayoutMenus.contextMenu(Window.window, part, part, part) : null\n"
                                     "    }\n"
                                     "    Page { id: first }\n"
                                     "    Page { id: second }\n"
                                     "}\n"));
        QVERIFY(root);
        QCoreApplication::processEvents();
        auto* const first = root->property("first").value<QObject*>();
        auto* const second = root->property("second").value<QObject*>();
        QVERIFY(first);
        QVERIFY(second);
        QObject* const menu = first->property("menu").value<QObject*>();
        QVERIFY(menu);
        QCOMPARE(second->property("menu").value<QObject*>(), menu);
    }

    /// The open menu holds the history input of its window, so that the
    /// window does not step to another page under it.
    void layoutMenus_openMenuHoldsHistoryInput()
    {
        QQmlEngine engine;
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "Window {\n"
                                     "    width: 200; height: 200\n"
                                     "    property var events: []\n"
                                     "    function holdHistoryInput(owner) { events = events.concat([\"hold\"]); }\n"
                                     "    function releaseHistoryInput(owner) { events = events.concat([\"release\"]); "
                                     "}\n"
                                     "    property QtObject part: QtObject {}\n"
                                     "    function menu() { return LayoutMenus.contextMenu(this, part, part, part); }\n"
                                     "}\n"));
        QVERIFY(root);
        QVariant result;
        QMetaObject::invokeMethod(root.get(), "menu", Q_RETURN_ARG(QVariant, result));
        QObject* const menu = result.value<QObject*>();
        QVERIFY(menu);
        QVERIFY(menu->setProperty("visible", true));
        QTRY_COMPARE(strings(root->property("events")), QStringList{QStringLiteral("hold")});
        QVERIFY(menu->setProperty("visible", false));
        QTRY_COMPARE(strings(root->property("events")),
                     (QStringList{QStringLiteral("hold"), QStringLiteral("release")}));
    }

    /// A plain QQuickWindow, as a QQuickView has, gets a menu too.
    void layoutMenus_takeAPlainQuickWindow()
    {
        QQmlEngine engine;
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "QtObject {\n"
                                     "    property QtObject part: QtObject {}\n"
                                     "    function menu(w) { return LayoutMenus.contextMenu(w, part, part, part); }\n"
                                     "}\n"));
        QVERIFY(root);
        QQuickWindow window;
        QVariant result;
        QMetaObject::invokeMethod(root.get(), "menu", Q_RETURN_ARG(QVariant, result),
                                  Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(&window))));
        QObject* const menu = result.value<QObject*>();
        QVERIFY(menu);
        QCOMPARE(menu->parent(), window.contentItem());
    }

    /// The label of each aspect-ratio key, and the "All Monitors" label for
    /// an unknown key.
    void aspectRatioLabels_labelEachKey()
    {
        QQmlEngine engine;
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "QtObject {\n"
                                     "    readonly property string ultrawide: AspectRatioLabels.label(\"ultrawide\")\n"
                                     "    readonly property string unknown: AspectRatioLabels.label(\"square\")\n"
                                     "    readonly property int count: Object.keys(AspectRatioLabels.labels).length\n"
                                     "}\n"));
        QVERIFY(root);
        QCOMPARE(root->property("ultrawide").toString(), QStringLiteral("Ultrawide (21:9)"));
        QCOMPARE(root->property("unknown").toString(), QStringLiteral("All Monitors"));
        QCOMPARE(root->property("count").toInt(), 5);
    }

    /// The pages call the translations of the module from QML.
    void i18n_fromQml()
    {
        QQmlEngine engine;
        const std::unique_ptr<QObject> root = create(
            engine,
            QByteArrayLiteral("import QtQuick\n"
                              "import org.phosphor.placementsettings\n"
                              "QtObject {\n"
                              "    readonly property string text: PlacementI18n.i18nc(\"@info\", \"%1 of %2\", 2, 5)\n"
                              "    readonly property string plural: PlacementI18n.i18np(\"%n row\", \"%n rows\", 3)\n"
                              "}\n"));
        QVERIFY(root);
        QCOMPARE(root->property("text").toString(), QStringLiteral("2 of 5"));
        QCOMPARE(root->property("plural").toString(), QStringLiteral("3 rows"));
    }

    /// The live previews create the shader item of the rendering library
    /// under both names.
    void shaderItems_areCreatable()
    {
        QQmlEngine engine;
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "Item {\n"
                                     "    property Item animation: AnimationShaderItem {}\n"
                                     "    property Item pointer: PointerShaderItem {}\n"
                                     "}\n"));
        QVERIFY(root);
        auto* const animation = root->property("animation").value<QQuickItem*>();
        auto* const pointer = root->property("pointer").value<QQuickItem*>();
        QVERIFY(animation);
        QVERIFY(pointer);
        QCOMPARE(QString::fromLatin1(animation->metaObject()->className()),
                 QString::fromLatin1(pointer->metaObject()->className()));
    }

    /// The import menu of the layouts lists the items of each import source
    /// together and in the order of the sources, the config import before
    /// the file import, also after it opens again.
    void manageCard_importMenuKeepsTheSourcesInOrder()
    {
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        const std::unique_ptr<QObject> root = create(
            engine,
            QByteArrayLiteral("import QtQuick\n"
                              "import org.phosphor.placementsettings\n"
                              "LayoutManageCard {\n"
                              "    viewMode: 0\n"
                              "    library: QtObject {\n"
                              "        function layoutImportSources() {\n"
                              "            return [{ id: \"a\", importLabel: \"Config A\", fileLabel: \"File A\" },\n"
                              "                    { id: \"b\", importLabel: \"Config B\", fileLabel: \"\" },\n"
                              "                    { id: \"c\", importLabel: \"\", fileLabel: \"File C\" }];\n"
                              "        }\n"
                              "        function layoutImportConfigAvailable(id) { return id === \"a\"; }\n"
                              "    }\n"
                              "}\n"));
        QVERIFY(root);
        auto* const menu = root->findChild<QObject*>(QStringLiteral("layoutImportMenu"));
        QVERIFY(menu);
        const auto texts = [menu]() {
            QStringList result;
            const int count = menu->property("count").toInt();
            for (int i = 0; i < count; ++i) {
                QQuickItem* item = nullptr;
                QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i));
                result << (item ? item->property("text").toString() : QString());
            }
            return result;
        };
        const QStringList expected{QStringLiteral("Import Layout File…"),
                                   QString(),
                                   QStringLiteral("Config A"),
                                   QStringLiteral("File A"),
                                   QStringLiteral("Config B"),
                                   QStringLiteral("File C")};
        for (int open = 0; open < 2; ++open) {
            QMetaObject::invokeMethod(menu, "aboutToShow");
            QCOMPARE(texts(), expected);
        }
    }

    /// A layout page reaches LayoutCard of Phosphor.Components through
    /// LayoutThumbnail, which declares the strip properties itself and hands
    /// them on. Tested at the card only, it would pass with the thumbnail
    /// unwired.
    void layoutThumbnail_forwardsTheStripPropertiesToItsCard()
    {
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "LayoutThumbnail {\n"
                                     "    layout: ({ zones: [], displayName: \"Fixture\" })\n"
                                     "    stripAxisHint: \"vertical\"\n"
                                     "    stripEmptyCaption: \"No windows on the strip yet\"\n"
                                     "}\n"));
        QVERIFY(root);
        bool sawCaption = false;
        const auto children = root->findChildren<QQuickItem*>();
        for (QQuickItem* child : children) {
            const QVariant caption = child->property("caption");
            if (caption.isValid() && caption.toString() == QLatin1String("No windows on the strip yet")) {
                sawCaption = true;
                QCOMPARE(child->property("verticalAxis").toBool(), true);
            }
        }
        QVERIFY(sawCaption);
    }

    /// A scoped card shows the monitor scope chip only when it has both the
    /// scope and the overrides.
    void scopedCard_showsTheChipWithScopeAndOverrides()
    {
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        const std::unique_ptr<QObject> root =
            create(engine,
                   QByteArrayLiteral("import QtQuick\n"
                                     "import org.phosphor.placementsettings\n"
                                     "Item {\n"
                                     "    width: 400; height: 300\n"
                                     "    property QtObject scopePart: QtObject {\n"
                                     "        signal changed()\n"
                                     "        property string scopeScreenName: \"\"\n"
                                     "        property var screens: []\n"
                                     "        function physicalScreenId(name) { return name; }\n"
                                     "    }\n"
                                     "    property QtObject overridesPart: QtObject {\n"
                                     "        signal changed()\n"
                                     "        function hasOverrides(screen, section) { return false; }\n"
                                     "        function clearOverrides(screen, section) {}\n"
                                     "    }\n"
                                     "    property alias card: card\n"
                                     "    ScopedSettingsCard {\n"
                                     "        id: card\n"
                                     "        width: 400\n"
                                     "        headerText: \"Card\"\n"
                                     "        scopeSection: \"gap\"\n"
                                     "        contentItem: Item { implicitHeight: 10 }\n"
                                     "    }\n"
                                     "}\n"));
        QVERIFY(root);
        auto* const card = root->property("card").value<QQuickItem*>();
        QVERIFY(card);
        auto* const loader = card->findChild<QObject*>(QStringLiteral("headerAccessoryLoader"));
        QVERIFY(loader);
        QCOMPARE(loader->property("active").toBool(), false);

        card->setProperty("scope", root->property("scopePart"));
        QCOMPARE(loader->property("active").toBool(), false);
        card->setProperty("scopeOverrides", root->property("overridesPart"));
        QCOMPARE(loader->property("active").toBool(), true);
        QTRY_VERIFY(loader->property("item").value<QObject*>());
        QCOMPARE(loader->property("item").value<QObject*>()->property("section").toString(), QStringLiteral("gap"));

        card->setProperty("scope", QVariant::fromValue<QObject*>(nullptr));
        QCOMPARE(loader->property("active").toBool(), false);
    }

    /// The sidebar draws the symbols of Phosphor.Design only. A name that it
    /// does not know leaves an empty space in front of the page.
    void moduleMetadata_iconsAreInPhosphorDesign()
    {
        QQmlEngine engine;
        QObject* icons = engine.singletonInstance<QObject*>("Phosphor.Design", "Icons");
        QVERIFY(icons != nullptr);
        QStringList unknown;
        const auto check = [&](const QString& where, const QString& icon) {
            bool isKnown = false;
            QVERIFY(QMetaObject::invokeMethod(icons, "has", Q_RETURN_ARG(bool, isKnown), Q_ARG(QString, icon)));
            if (!isKnown) {
                unknown.append(where + QLatin1String(": ") + icon);
            }
        };
        for (const char* source :
             {"module/placement-module.json", "snapping-module/placement-snapping-module.json",
              "tiling-module/placement-tiling-module.json", "scrolling-module/placement-scrolling-module.json"}) {
            const QString file = QString::fromLatin1(source);
            const QJsonObject metadata = QJsonDocument::fromJson(PlacementTest::readModuleFile(file).toUtf8()).object();
            const QJsonArray pages = metadata.value(QLatin1String("Pages")).toArray();
            QVERIFY2(!pages.isEmpty(), source);
            if (metadata.contains(QLatin1String("Icon"))) {
                check(file, metadata.value(QLatin1String("Icon")).toString());
            }
            for (const QJsonValue& page : pages) {
                check(page.toObject().value(QLatin1String("Id")).toString(),
                      page.toObject().value(QLatin1String("Icon")).toString());
            }
        }
        QCOMPARE(unknown, QStringList());
    }
};

QTEST_MAIN(TestPlacementQmlModule)
#include "test_placement_qml_module.moc"
