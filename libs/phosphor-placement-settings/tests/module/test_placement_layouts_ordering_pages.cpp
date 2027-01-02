// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3e ported Layouts & Ordering QML files of
// `placement.so` (Phosphor.Design + Phosphor.Settings + Phosphor.Style +
// QtQuick.Templates, zero Kirigami, zero QtQuick.Controls, zero
// Phosphor.Components, zero PhosphorMotionAnimation):
//   * Static source purity across ALL 12 QML files in qml/pages/layouts/ plus
//     qml/OrderingPage.qml, qml/pages/priority/PriorityPage.qml, and
//     qml/pages/shortcuts/ShortcutsPage.qml
//   * LayoutBrowserPage (snapping-layouts, tiling-library, scrolling-templates):
//     search, filter popover, group/sort, grid delegates, context menu, manage
//     card, and NewLayoutDialog modal open/step/Back/Return/close/focus restore
//   * GapsSettingsCard: inner/outer gap spins, per-side switch, focused reset
//   * QuickLayoutSlotsCard & LayoutComboBox: 9 quick-slot rows, preview popup,
//     assign and clear slot
//   * PriorityPage / OrderingPage (snapping, tiling, scrolling priority modes):
//     reorder via buttons, reset to default order, segmented mode binding
//     preservation across click + revealAnchor
//   * Offscreen dark + light screenshot rendering (PHASE57_W3E_SHOT_DIR) for
//     layouts-browser, ordering-page, and new-layout-dialog (6 PNGs total)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/PageController.h>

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
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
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

QObject* findObjectChild(QObject* node, const QString& objectName)
{
    if (node == nullptr) {
        return nullptr;
    }
    if (node->objectName() == objectName) {
        return node;
    }
    return node->findChild<QObject*>(objectName);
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
            property int historyHolds: 0
            property var toasts: []

            function holdHistoryInput(owner) { historyHolds += 1; }
            function releaseHistoryInput(owner) { historyHolds -= 1; }
            function showPassiveNotification(msg) { toasts = toasts.concat([String(msg)]); }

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
    wrapper.setData(qml, QUrl(QStringLiteral("qrc:/test/LayoutsOrderingHostWindow.qml")));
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

class FakeScopeHelper : public QObject
{
    Q_OBJECT

public:
    explicit FakeScopeHelper(QObject* parent = nullptr)
        : QObject(parent)
    {
        m_values.insert(QStringLiteral("primaryGap"), 8);
        m_values.insert(QStringLiteral("outerGap"), 12);
        m_values.insert(QStringLiteral("perSideOuterGaps"), false);
        m_values.insert(QStringLiteral("outerGapTop"), 12);
        m_values.insert(QStringLiteral("outerGapBottom"), 12);
        m_values.insert(QStringLiteral("outerGapLeft"), 12);
        m_values.insert(QStringLiteral("outerGapRight"), 12);
    }

    Q_INVOKABLE QVariant value(const QString& anchor, const QString& overrideKey) const
    {
        Q_UNUSED(overrideKey);
        return m_values.value(anchor, 0);
    }

    Q_INVOKABLE void write(const QString& anchor, const QString& overrideKey, const QVariant& val)
    {
        Q_UNUSED(overrideKey);
        if (m_values.value(anchor) == val) {
            return;
        }
        m_values.insert(anchor, val);
        Q_EMIT changed();
    }

    QVariantMap m_values;

Q_SIGNALS:
    void changed();
};

} // namespace

class TestPlacementLayoutsOrderingPages : public QObject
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
            return pageOut != nullptr && pageOut->width() > 0 && pageOut->height() > 0;
        });
        return loaded && pageOut != nullptr;
    }

    static void capturePage(QQuickWindow* window, const QString& path)
    {
        QVERIFY(window != nullptr);
        QImage shot;
        QTRY_VERIFY([&]() {
            window->requestUpdate();
            QCoreApplication::processEvents();
            shot = window->grabWindow();
            return !shot.isNull() && shot.width() == 1000 && shot.height() == 820 && imageHasVisualVariance(shot);
        }());
        if (!path.isEmpty()) {
            QVERIFY2(shot.save(path), qPrintable(QStringLiteral("Failed to save screenshot: ") + path));
        }
    }

private Q_SLOTS:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("phosphor-works"));
        QCoreApplication::setOrganizationDomain(QStringLiteral("phosphor.works"));
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));

        // Seed bundled snapping layouts into the isolated test XDG_DATA_HOME so
        // LayoutBrowserPage, QuickLayoutSlotsCard, LayoutComboBox, OrderingPage,
        // and the screenshots exercise real multi-zone layouts.
        const QString userLayoutsDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + QStringLiteral("/phosphor-works/layouts");
        QVERIFY(QDir().mkpath(userLayoutsDir));
        const QDir bundledDir(QStringLiteral(P_ENGINE_DATA_DIR "/layouts"));
        const QStringList bundled = bundledDir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
        int copied = 0;
        for (const QString& name : bundled) {
            const QString dst = userLayoutsDir + QLatin1Char('/') + name;
            if (!QFileInfo::exists(dst)) {
                QFile::copy(bundledDir.filePath(name), dst);
            }
            if (++copied >= 6) {
                break;
            }
        }
        QVERIFY(copied >= 2);
    }

    void init()
    {
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("(\\.(qml|js)|<Unknown File>):\\d+|should be coerced|Binding loop")));
    }

    void qmlSources_everyFileInLayoutsAndOrderingIsZeroKirigamiAndPureDesign()
    {
        const QString layoutsRoot = QStringLiteral(P_MODULE_QML_DIR "/pages/layouts");
        QStringList files;
        QDirIterator it(layoutsRoot, {QStringLiteral("*.qml")}, QDir::Files);
        while (it.hasNext()) {
            const QString abs = it.next();
            files << QStringLiteral("qml/pages/layouts/") + QDir(layoutsRoot).relativeFilePath(abs);
        }
        files.sort();
        QCOMPARE(files.size(), 12);
        files << QStringLiteral("qml/OrderingPage.qml") << QStringLiteral("qml/pages/priority/PriorityPage.qml")
              << QStringLiteral("qml/pages/shortcuts/ShortcutsPage.qml");

        const QRegularExpression controlsRe(QStringLiteral(R"(\bimport\s+QtQuick\.Controls\b)"));
        const QRegularExpression componentsRe(QStringLiteral(R"(\bimport\s+Phosphor\.Components\b)"));
        const QRegularExpression unannotatedTypedFnRe(
            QStringLiteral(R"(\bfunction\s+[A-Za-z_][A-Za-z0-9_]*\s*\([^)]*:[^)]*\)\s*\{)"));

        for (const QString& rel : std::as_const(files)) {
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

    void layoutBrowserPage_searchFilterGroupSortContextMenuAndNewLayoutDialog()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* ctrl = h.controller(QStringLiteral("snapping-layouts"));
        QVERIFY(ctrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("snapping-layouts")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));
        if (QTest::currentTestFailed()) {
            return;
        }
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Manage card collapse/expand
        QQuickItem* manageCard = nullptr;
        QTRY_VERIFY((manageCard = findVisualChild(page, QStringLiteral("layoutManageCard"))) != nullptr);
        QQuickItem* manageToggle = nullptr;
        QTRY_VERIFY((manageToggle = findVisualChild(manageCard, QStringLiteral("layoutManageToggleButton")))
                    != nullptr);
        QCOMPARE(manageCard->property("expanded").toBool(), true);
        QMetaObject::invokeMethod(manageToggle, "clicked");
        QCOMPARE(manageCard->property("expanded").toBool(), false);
        QMetaObject::invokeMethod(manageToggle, "clicked");
        QCOMPARE(manageCard->property("expanded").toBool(), true);

        // Filter bar + filter popup + reset
        QQuickItem* filterButton = nullptr;
        QTRY_VERIFY((filterButton = findVisualChild(page, QStringLiteral("layoutBrowserFilterButton"))) != nullptr);
        QQuickItem* filterBar = nullptr;
        QTRY_VERIFY((filterBar = findVisualChild(page, QStringLiteral("layoutFilterBar"))) != nullptr);
        QObject* filterPopup = findObjectChild(filterBar, QStringLiteral("layoutFilterPopup"));
        QVERIFY(filterPopup != nullptr);

        QMetaObject::invokeMethod(filterButton, "clicked");
        QTRY_VERIFY(filterPopup->property("opened").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 1);

        QMetaObject::invokeMethod(filterBar, "_applyFilterToggle", Q_ARG(QString, QStringLiteral("showBuiltInLayouts")),
                                  Q_ARG(bool, false));
        QCOMPARE(filterBar->property("hasActiveFilters").toBool(), true);
        QMetaObject::invokeMethod(filterBar, "resetFilters");
        QCOMPARE(filterBar->property("hasActiveFilters").toBool(), false);

        QMetaObject::invokeMethod(filterPopup, "close");
        QTRY_VERIFY(!filterPopup->property("visible").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 0);

        // Search field filters and clears
        QQuickItem* searchField = nullptr;
        QTRY_VERIFY((searchField = findVisualChild(page, QStringLiteral("layoutBrowserSearchField"))) != nullptr);
        // Ctrl+F goes to the search field, and the field comes into view from
        // the end of the page.
        const auto fieldTop = [&] {
            return searchField->mapToItem(page, QPointF()).y();
        };
        window->contentItem()->forceActiveFocus();
        // The second time, the field has the focus already.
        for (int press = 0; press < 2; ++press) {
            page->setProperty("contentY", page->property("contentHeight").toReal() - page->height());
            QTest::qWait(100);
            QVERIFY2(fieldTop() < 0, qPrintable(QString::number(fieldTop())));
            QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
            QTRY_VERIFY(searchField->hasActiveFocus());
            QTRY_VERIFY(fieldTop() >= 0 && fieldTop() < page->height());
        }

        // It selects the text.
        searchField->setProperty("text", QStringLiteral("zone"));
        searchField->setFocus(false);
        QVERIFY(!searchField->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(searchField->hasActiveFocus());
        QCOMPARE(searchField->property("selectedText").toString(), QStringLiteral("zone"));
        searchField->setProperty("text", QStringLiteral("zzznomatch999"));
        QTRY_COMPARE(filterBar->property("filterText").toString(), QStringLiteral("zzznomatch999"));
        QQuickItem* emptyState = findVisualChild(page, QStringLiteral("layoutBrowserEmptyState"));
        QVERIFY(emptyState != nullptr);
        QTRY_VERIFY(emptyState->isVisible());
        QMetaObject::invokeMethod(filterBar, "resetFilters");
        QTRY_COMPARE(filterBar->property("filterText").toString(), QString());

        // Group and sort controls
        QQuickItem* sortDir = findVisualChild(filterBar, QStringLiteral("layoutFilterSortDirButton"));
        QVERIFY(sortDir != nullptr);
        const bool wasAsc = filterBar->property("sortAscending").toBool();
        QMetaObject::invokeMethod(sortDir, "clicked");
        QCOMPARE(filterBar->property("sortAscending").toBool(), !wasAsc);
        QMetaObject::invokeMethod(sortDir, "clicked");
        QCOMPARE(filterBar->property("sortAscending").toBool(), wasAsc);

        // Context menu opens and closes with balanced history hold
        QObject* contextMenu = page->property("_contextMenu").value<QObject*>();
        QVERIFY(contextMenu != nullptr);
        QVariantMap sampleLayout{
            {QStringLiteral("id"), QStringLiteral("{00000000-0000-4000-8000-000000000001}")},
            {QStringLiteral("displayName"), QStringLiteral("Sample")},
            {QStringLiteral("isAutotile"), false},
            {QStringLiteral("isScrollingTemplate"), false},
            {QStringLiteral("isSystem"), true},
            {QStringLiteral("aspectRatioClass"), QStringLiteral("standard")},
        };
        QMetaObject::invokeMethod(contextMenu, "showForLayout", Q_ARG(QVariant, sampleLayout));
        QTRY_VERIFY(contextMenu->property("visible").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 1);
        QMetaObject::invokeMethod(contextMenu, "close");
        QTRY_VERIFY(!contextMenu->property("visible").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 0);

        // NewLayoutDialog modal open -> select template -> Next -> Back -> Next -> close focus restore
        QQuickItem* newButton = nullptr;
        QTRY_VERIFY((newButton = findVisualChild(page, QStringLiteral("layoutBrowserNewButton"))) != nullptr);
        newButton->forceActiveFocus();
        QTRY_VERIFY(newButton->hasActiveFocus());

        QObject* newLayoutDialog = findObjectChild(page, QStringLiteral("newLayoutDialog"));
        QVERIFY(newLayoutDialog != nullptr);
        QObject* dialogPopup = findObjectChild(newLayoutDialog, QStringLiteral("newLayoutDialogPopup"));
        QVERIFY(dialogPopup != nullptr);

        QMetaObject::invokeMethod(newButton, "clicked");
        QTRY_VERIFY(dialogPopup->property("opened").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 1);
        QCOMPARE(newLayoutDialog->property("currentStep").toInt(), 0);

        QQuickItem* dialogCard = qobject_cast<QQuickItem*>(dialogPopup->property("contentItem").value<QObject*>());
        QVERIFY(dialogCard != nullptr);
        QQuickItem* columnsCard = nullptr;
        QTRY_VERIFY((columnsCard = findVisualChild(dialogCard, QStringLiteral("templateCard_columns"))) != nullptr);
        QMetaObject::invokeMethod(columnsCard, "clicked");
        QCOMPARE(newLayoutDialog->property("selectedType").toString(), QStringLiteral("columns"));

        // Step 0 -> Step 1 via DialogCard accepted
        QMetaObject::invokeMethod(dialogCard, "accepted");
        QTRY_COMPARE(newLayoutDialog->property("currentStep").toInt(), 1);

        QQuickItem* nameField = nullptr;
        QTRY_VERIFY((nameField = findVisualChild(dialogCard, QStringLiteral("newLayoutNameField"))) != nullptr);
        QTRY_VERIFY(nameField->hasActiveFocus());
        QVERIFY(!nameField->property("text").toString().isEmpty());

        QQuickItem* bodyFlick = findVisualChild(dialogCard, QStringLiteral("newLayoutBodyFlickable"));
        QVERIFY(bodyFlick != nullptr);
        QCOMPARE(bodyFlick->property("contentY").toReal(), 0.0);

        // Set error text and verify Back clears error, resets scroll, and restores focus to dialogCard
        newLayoutDialog->setProperty("_errorText", QStringLiteral("Simulated error"));
        QMetaObject::invokeMethod(dialogCard, "extraClicked");
        QTRY_COMPARE(newLayoutDialog->property("currentStep").toInt(), 0);
        QCOMPARE(newLayoutDialog->property("_errorText").toString(), QString());
        QCOMPARE(bodyFlick->property("contentY").toReal(), 0.0);
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        QVERIFY(!dialogCard->property("visualFocus").toBool());

        // A button "Back" that shows the focus hands the ring on to the card.
        QMetaObject::invokeMethod(dialogCard, "accepted");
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
        QTRY_COMPARE(newLayoutDialog->property("currentStep").toInt(), 0);
        QTRY_VERIFY(dialogCard->hasActiveFocus());
        QVERIFY(dialogCard->property("visualFocus").toBool());

        // Switching template also clears any error
        newLayoutDialog->setProperty("_errorText", QStringLiteral("Another error"));
        QQuickItem* gridCard = findVisualChild(dialogCard, QStringLiteral("templateCard_grid"));
        QVERIFY(gridCard != nullptr);
        QMetaObject::invokeMethod(gridCard, "clicked");
        QCOMPARE(newLayoutDialog->property("_errorText").toString(), QString());

        // Close dialog and verify focus restores to newButton & history hold releases
        QMetaObject::invokeMethod(dialogCard, "rejected");
        QTRY_VERIFY(!dialogPopup->property("opened").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 0);
        QTRY_VERIFY(newButton->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// The button of the tiling library opens the wizard for a new algorithm,
    /// the first time and again after the user closed it.
    void layoutBrowserPage_newAlgorithmButtonOpensTheWizard()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QString pageId = QStringLiteral("tiling-library");
        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(pageId), h.controller(pageId), &h.app, true);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* page = nullptr;
        QVERIFY(waitReady(winObj.get(), window, page));

        auto* button = page->findChild<QQuickItem*>(QStringLiteral("layoutBrowserNewButton"));
        QVERIFY(button != nullptr);
        for (int round = 0; round < 2; ++round) {
            const QPointF center = button->mapToScene(QPointF(button->width() / 2, button->height() / 2));
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center.toPoint());
            QObject* popup = nullptr;
            QTRY_VERIFY((popup = page->findChild<QObject*>(QStringLiteral("newAlgorithmPopup"))) != nullptr);
            QTRY_VERIFY(popup->property("opened").toBool());
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!popup->property("visible").toBool());
        }
    }

    void layoutBrowserPage_tilingAndScrollingModesLoadCleanly()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        for (const QString& pageId : {QStringLiteral("tiling-library"), QStringLiteral("scrolling-templates")}) {
            QObject* ctrl = h.controller(pageId);
            QVERIFY2(ctrl != nullptr, qPrintable(pageId));

            QStringList warnings;
            QQmlEngine engine;
            connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
                for (const QQmlError& err : list) {
                    warnings.append(err.toString());
                }
            });

            std::unique_ptr<QObject> winObj = createWindowHost(engine, h.qmlSource(pageId), ctrl, &h.app, true);
            QVERIFY2(winObj != nullptr, qPrintable(pageId));

            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY2(waitReady(winObj.get(), window, page), qPrintable(pageId));
            if (QTest::currentTestFailed()) {
                return;
            }
            QVERIFY2(warnings.isEmpty(), qPrintable(pageId + QStringLiteral(": ") + warnings.join(QLatin1Char('\n'))));
        }
    }

    void gapsSettingsCard_spinsPerSideAndFocusedReset()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("window-appearance")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);

        FakeScopeHelper scopeHelper;

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QQmlComponent comp(&engine);
        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ctrl
                property var helper
                property alias card: gapsCard
                width: 800
                height: 600
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }
                GapsSettingsCard {
                    id: gapsCard
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    controller: win.ctrl
                    scopeHelper: win.helper
                }
            }
        )");
        comp.setData(qml, QUrl(QStringLiteral("qrc:/test/GapsCardHost.qml")));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ctrl"), QVariant::fromValue(static_cast<QObject*>(ctrl)));
        initProps.insert(QStringLiteral("helper"), QVariant::fromValue(static_cast<QObject*>(&scopeHelper)));
        std::unique_ptr<QObject> winObj(comp.createWithInitialProperties(initProps));
        QVERIFY2(winObj != nullptr, qPrintable(comp.errorString()));

        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* card = winObj->property("card").value<QQuickItem*>();
        QVERIFY(card != nullptr);

        QQuickItem* primarySpin = nullptr;
        QTRY_VERIFY((primarySpin = findVisualChild(card, QStringLiteral("primaryGapSpin"))) != nullptr);
        QQuickItem* outerRow = nullptr;
        QTRY_VERIFY((outerRow = findVisualChild(card, QStringLiteral("row_outerGap"))) != nullptr);
        QQuickItem* topRow = nullptr;
        QTRY_VERIFY((topRow = findVisualChild(card, QStringLiteral("row_outerGapTop"))) != nullptr);
        QQuickItem* perSideSwitch = nullptr;
        QTRY_VERIFY((perSideSwitch = findVisualChild(card, QStringLiteral("perSideOuterGapsSwitch"))) != nullptr);

        QVERIFY(outerRow->isVisible());
        QVERIFY(!topRow->isVisible());

        // Toggle per-side outer gaps ON -> outerGap hides, Top/Bottom/Left/Right show
        perSideSwitch->setProperty("checked", true);
        QMetaObject::invokeMethod(perSideSwitch, "toggled");
        QCOMPARE(scopeHelper.m_values.value(QStringLiteral("perSideOuterGaps")).toBool(), true);
        QTRY_VERIFY(!outerRow->isVisible());
        QTRY_VERIFY(topRow->isVisible());

        // Modify primary gap spin and verify focused reset syncs editor cleanly
        primarySpin->forceActiveFocus();
        QTRY_VERIFY(primarySpin->hasActiveFocus());
        primarySpin->setProperty("value", 24);
        QMetaObject::invokeMethod(primarySpin, "valueModified");
        QCOMPARE(scopeHelper.m_values.value(QStringLiteral("primaryGap")).toInt(), 24);

        QQuickItem* primaryRow = findVisualChild(card, QStringLiteral("row_primaryGap"));
        QVERIFY(primaryRow != nullptr);
        QMetaObject::invokeMethod(primaryRow, "reset");
        QTRY_VERIFY(!primarySpin->hasActiveFocus());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void gapsSettingsCard_realScopeHelperAndScreenBarReset()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* ctrl =
            qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(QStringLiteral("window-appearance")));
        QVERIFY(ctrl != nullptr);
        QVERIFY(ctrl->values() != nullptr);
        QObject* scopePart = partOf(h, QStringLiteral("window-appearance"), "scope");
        QObject* overridesPart = partOf(h, QStringLiteral("window-appearance"), "overrides");
        QVERIFY(scopePart != nullptr);
        QVERIFY(overridesPart != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QQmlComponent comp(&engine);
        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ctrl
                property var scopePart
                property var overridesPart
                property alias card: gapsCard
                width: 800
                height: 600
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }
                PerScreenOverrideHelper {
                    id: realHelper
                    controller: win.ctrl
                    scope: win.scopePart
                    overrides: win.overridesPart
                }
                GapsSettingsCard {
                    id: gapsCard
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    controller: win.ctrl
                    scopeHelper: realHelper
                    scope: win.scopePart
                    scopeOverrides: win.overridesPart
                    scopeSection: "gap"
                }
            }
        )");
        comp.setData(qml, QUrl(QStringLiteral("qrc:/test/RealGapsCardHost.qml")));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ctrl"), QVariant::fromValue(static_cast<QObject*>(ctrl)));
        initProps.insert(QStringLiteral("scopePart"), QVariant::fromValue(scopePart));
        initProps.insert(QStringLiteral("overridesPart"), QVariant::fromValue(overridesPart));
        std::unique_ptr<QObject> winObj(comp.createWithInitialProperties(initProps));
        QVERIFY2(winObj != nullptr, qPrintable(comp.errorString()));

        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* card = winObj->property("card").value<QQuickItem*>();
        QVERIFY(card != nullptr);

        QQuickItem* screenBar = nullptr;
        QQuickItem* primarySpin = nullptr;
        QTRY_VERIFY((screenBar = findVisualChild(card, QStringLiteral("gapsCardScreenBar"))) != nullptr);
        QTRY_VERIFY((primarySpin = findVisualChild(card, QStringLiteral("primaryGapSpin"))) != nullptr);
        QVERIFY(screenBar->isVisible());
        QCOMPARE(screenBar->property("currentScreenModified").toBool(), false);

        const int globalPrimary = primarySpin->property("value").toInt();
        const int overridePrimary = globalPrimary == 28 ? 36 : 28;

        // Global edit + focused reset restores globalPrimary and clears focus cleanly.
        primarySpin->forceActiveFocus();
        QTRY_VERIFY(primarySpin->hasActiveFocus());
        primarySpin->setProperty("value", overridePrimary);
        QMetaObject::invokeMethod(primarySpin, "valueModified");
        QTRY_COMPARE(ctrl->values()->property("primaryGap").toInt(), overridePrimary);
        QQuickItem* primaryRow = findVisualChild(card, QStringLiteral("row_primaryGap"));
        QVERIFY(primaryRow != nullptr);
        QMetaObject::invokeMethod(primaryRow, "reset");
        QTRY_VERIFY(!primarySpin->hasActiveFocus());
        QTRY_COMPARE(primarySpin->property("value").toInt(), globalPrimary);

        const QString screen = QStringLiteral("DP-1");
        scopePart->setProperty("scopeScreenName", screen);
        QTRY_COMPARE(screenBar->property("currentScreen").toString(), screen);

        primarySpin->forceActiveFocus();
        QTRY_VERIFY(primarySpin->hasActiveFocus());
        primarySpin->setProperty("value", overridePrimary);
        QMetaObject::invokeMethod(primarySpin, "valueModified");
        QTRY_COMPARE(screenBar->property("currentScreenModified").toBool(), true);

        // Screen reset clears focus cleanly and updates currentScreenModified + spin value.
        QQuickItem* spinInput = primarySpin->property("contentItem").value<QQuickItem*>();
        QVERIFY(spinInput != nullptr);
        spinInput->setProperty("text", QStringLiteral("badgap"));
        QVERIFY(QMetaObject::invokeMethod(screenBar, "resetScreenRequested", Q_ARG(QString, screen)));
        QTRY_VERIFY(!primarySpin->hasActiveFocus());
        QTRY_COMPARE(screenBar->property("currentScreenModified").toBool(), false);
        QTRY_COMPARE(primarySpin->property("value").toInt(), globalPrimary);
        QVERIFY(spinInput->property("text").toString() != QLatin1String("badgap"));

        scopePart->setProperty("scopeScreenName", QString());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void quickLayoutSlotsCardAndLayoutComboBox_assignAndClearSlot()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* quickSlots = partOf(h, QStringLiteral("shortcuts"), "snappingSlots");
        QVERIFY(quickSlots != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QQmlComponent comp(&engine);
        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var slotsPart
                property alias card: slotsCard
                property int historyHolds: 0
                function holdHistoryInput(owner) { historyHolds += 1; }
                function releaseHistoryInput(owner) { historyHolds -= 1; }
                width: 900
                height: 760
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }
                QuickLayoutSlotsCard {
                    id: slotsCard
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    quickSlots: win.slotsPart
                }
            }
        )");
        comp.setData(qml, QUrl(QStringLiteral("qrc:/test/QuickSlotsHost.qml")));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("slotsPart"), QVariant::fromValue(quickSlots));
        std::unique_ptr<QObject> winObj(comp.createWithInitialProperties(initProps));
        QVERIFY2(winObj != nullptr, qPrintable(comp.errorString()));

        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* card = winObj->property("card").value<QQuickItem*>();
        QVERIFY(card != nullptr);

        // Verify all 9 slot rows and combos exist
        for (int i = 1; i <= 9; ++i) {
            QQuickItem* row = nullptr;
            QTRY_VERIFY((row = findVisualChild(card, QStringLiteral("quickSlotRow_") + QString::number(i))) != nullptr);
        }

        QQuickItem* combo1 = findVisualChild(card, QStringLiteral("quickSlotCombo_1"));
        QVERIFY(combo1 != nullptr);
        QTRY_VERIFY(combo1->property("count").toInt() >= 1);

        // Open LayoutComboBox popup and verify history hold balances on close
        QObject* popup = combo1->property("popup").value<QObject*>();
        QVERIFY(popup != nullptr);
        QMetaObject::invokeMethod(popup, "open");
        QTRY_VERIFY(popup->property("opened").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 1);
        QMetaObject::invokeMethod(popup, "close");
        QTRY_VERIFY(!popup->property("visible").toBool());
        QCOMPARE(winObj->property("historyHolds").toInt(), 0);

        // Assign first real layout if present, then clear via clear button
        const int count = combo1->property("count").toInt();
        if (count > 1) {
            combo1->setProperty("currentIndex", 1);
            QMetaObject::invokeMethod(combo1, "activated", Q_ARG(int, 1));
            QTRY_VERIFY(!combo1->property("currentLayoutId").toString().isEmpty());

            QQuickItem* clearBtn = findVisualChild(card, QStringLiteral("quickSlotClearButton_1"));
            QVERIFY(clearBtn != nullptr);
            QTRY_VERIFY(clearBtn->isEnabled());
            QMetaObject::invokeMethod(clearBtn, "clicked");
            QTRY_COMPARE(combo1->property("currentLayoutId").toString(), QString());
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void orderingPage_reorderAndResetAcrossModes()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* ctrl = h.controller(QStringLiteral("priority"));
        QVERIFY(ctrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("priority")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);

        QQuickWindow* window = nullptr;
        QQuickItem* priorityPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, priorityPage));
        if (QTest::currentTestFailed()) {
            return;
        }

        QQuickItem* page = findVisualChild(priorityPage, QStringLiteral("orderingPage"));
        QVERIFY(page != nullptr);

        QQuickItem* resetBtn = nullptr;
        QTRY_VERIFY((resetBtn = findVisualChild(page, QStringLiteral("orderingResetButton"))) != nullptr);
        QQuickItem* row0 = findVisualChild(page, QStringLiteral("orderingRow_0"));
        QQuickItem* row1 = findVisualChild(page, QStringLiteral("orderingRow_1"));
        if (row0 != nullptr && row1 != nullptr) {
            const QString before0 = row0->property("itemName").toString();
            const QString before1 = row1->property("itemName").toString();
            QQuickItem* moveDown0 = findVisualChild(row0, QStringLiteral("moveDownButton_0"));
            QVERIFY(moveDown0 != nullptr);
            QMetaObject::invokeMethod(moveDown0, "clicked");

            QTRY_VERIFY(page->property("hasCustomOrder").toBool());
            QTRY_VERIFY(resetBtn->isEnabled());
            QQuickItem* afterRow0 = nullptr;
            QQuickItem* afterRow1 = nullptr;
            QTRY_VERIFY((afterRow0 = findVisualChild(page, QStringLiteral("orderingRow_0"))) != nullptr
                        && afterRow0->property("itemName").toString() == before1);
            QTRY_VERIFY((afterRow1 = findVisualChild(page, QStringLiteral("orderingRow_1"))) != nullptr
                        && afterRow1->property("itemName").toString() == before0);

            QMetaObject::invokeMethod(resetBtn, "clicked");
            QTRY_VERIFY(!page->property("hasCustomOrder").toBool());
            QTRY_VERIFY(!resetBtn->isEnabled());
        }

        // Regression: clicking Tiling in priorityModeSelector must not sever the
        // Binding from activeMode so a subsequent revealAnchor("scrollingOrdering")
        // updates modeSelector.value to "scrolling".
        QQuickItem* modeSelector = findVisualChild(priorityPage, QStringLiteral("priorityModeSelector"));
        QVERIFY(modeSelector != nullptr);
        QQuickItem* tilingOption = nullptr;
        const std::function<QQuickItem*(QQuickItem*)> findTilingOption = [&](QQuickItem* node) -> QQuickItem* {
            if (node == nullptr) {
                return nullptr;
            }
            if (node->property("text").toString() == QLatin1String("Tiling")) {
                return node->parentItem();
            }
            for (QQuickItem* child : node->childItems()) {
                if (QQuickItem* found = findTilingOption(child)) {
                    return found;
                }
            }
            return nullptr;
        };
        tilingOption = findTilingOption(modeSelector);
        QVERIFY(tilingOption != nullptr);
        const QPoint tilingCenter =
            tilingOption->mapToScene(QPointF(tilingOption->width() / 2.0, tilingOption->height() / 2.0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, tilingCenter);
        QTRY_COMPARE(priorityPage->property("activeMode").toString(), QStringLiteral("tiling"));
        QCOMPARE(modeSelector->property("value").toString(), QStringLiteral("tiling"));

        QVERIFY(QMetaObject::invokeMethod(priorityPage, "revealAnchor",
                                          Q_ARG(QString, QStringLiteral("scrollingOrdering"))));
        QTRY_COMPARE(priorityPage->property("activeMode").toString(), QStringLiteral("scrolling"));
        QTRY_COMPARE(modeSelector->property("value").toString(), QStringLiteral("scrolling"));

        QVERIFY(QMetaObject::invokeMethod(priorityPage, "revealAnchor",
                                          Q_ARG(QString, QStringLiteral("snappingOrdering"))));
        QTRY_COMPARE(priorityPage->property("activeMode").toString(), QStringLiteral("snapping"));
        QTRY_COMPARE(modeSelector->property("value").toString(), QStringLiteral("snapping"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    // The dragged row lies over other rows. Their text must not show through it.
    void orderingPage_draggedRowIsOpaque()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* ctrl = h.controller(QStringLiteral("priority"));
        QVERIFY(ctrl != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("priority")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* priorityPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, priorityPage));
        if (QTest::currentTestFailed()) {
            return;
        }
        QQuickItem* page = findVisualChild(priorityPage, QStringLiteral("orderingPage"));
        QVERIFY(page != nullptr);

        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = findVisualChild(page, QStringLiteral("orderingRow_0"))) != nullptr);
        const QPoint start = row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
        for (int step = 1; step <= 6; ++step) {
            QTest::mouseMove(window, start + QPoint(0, step * 10));
        }
        QTRY_VERIFY(row->property("isDraggingRow").toBool());

        QQuickItem* ground = findVisualChild(row, QStringLiteral("dragGround"));
        QVERIFY(ground != nullptr);
        QVERIFY(ground->isVisible());
        QCOMPARE(ground->property("color").value<QColor>().alpha(), 255);
        // The keyboard does not move a row during the drag.
        const QString name = row->property("itemName").toString();
        row->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(row->property("index").toInt(), 0);

        // The row is still over the other rows when it goes to its place.
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(0, 60));
        QVERIFY(!row->property("isDraggingRow").toBool());
        QCOMPARE(row->property("itemName").toString(), name);
        QCOMPARE(row->property("index").toInt(), 1);
        QVERIFY(ground->isVisible());
        QTRY_VERIFY(!ground->isVisible());
        QCOMPARE(row->y(), row->property("baseY").toReal());

        // A row that is dropped above the list is in its place at the release.
        const QPoint again = row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, again);
        for (int step = 1; step <= 6; ++step) {
            QTest::mouseMove(window, again - QPoint(0, step * 15));
        }
        QVERIFY(ground->isVisible());
        QCOMPARE(row->y(), 0.0);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, again - QPoint(0, 90));
        QCOMPARE(row->property("index").toInt(), 0);
        QTRY_VERIFY(!ground->isVisible());
    }

    // The ring is 4 px outside its row. Nothing cuts it, and the next row does not cover it.
    void orderingPage_focusRingIsComplete_data()
    {
        QTest::addColumn<bool>("isDark");
        QTest::newRow("dark") << true;
        QTest::newRow("light") << false;
    }
    void orderingPage_focusRingIsComplete()
    {
        QFETCH(const bool, isDark);
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* ctrl = h.controller(QStringLiteral("priority"));
        QVERIFY(ctrl != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("priority")), ctrl, &h.app, isDark);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* priorityPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, priorityPage));
        if (QTest::currentTestFailed()) {
            return;
        }
        QQuickItem* page = findVisualChild(priorityPage, QStringLiteral("orderingPage"));
        QVERIFY(page != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(window));
        QQuickItem* const list = findVisualChild(page, QStringLiteral("orderContainer"));
        QVERIFY(list != nullptr);
        const auto rowAt = [page](int index) {
            return findVisualChild(page, QStringLiteral("orderingRow_%1").arg(index));
        };
        int last = 0;
        while (rowAt(last + 1) != nullptr) {
            ++last;
        }
        QVERIFY(last >= 2);

        const auto isRing = [](const QImage& shot, const QPointF& point, const QColor& color) {
            const QColor pixel = shot.pixelColor((point * shot.devicePixelRatio()).toPoint());
            return qAbs(pixel.red() - color.red()) <= 8 && qAbs(pixel.green() - color.green()) <= 8
                && qAbs(pixel.blue() - color.blue()) <= 8;
        };
        const QString shotDir = qEnvironmentVariable("PHASE57_W3E_SHOT_DIR");
        for (const int index : {0, last / 2, last}) {
            QQuickItem* const row = rowAt(index);
            row->forceActiveFocus(Qt::TabFocusReason);
            QVERIFY(row->property("visualFocus").toBool());
            QCoreApplication::processEvents(); // The page follows the focus.
            // The row comes to the middle of the view, so its neighbors show too.
            const qreal place = row->mapToItem(list, QPointF(0, 0)).y() + list->mapToScene(QPointF(0, 0)).y()
                - page->mapToScene(QPointF(0, 0)).y() + page->property("contentY").toReal();
            const qreal top = -page->property("topMargin").toReal();
            const qreal end = qMax(top, page->property("contentHeight").toReal() - page->height());
            QVERIFY(page->setProperty("contentY", std::round(qBound(top, place - page->height() / 2, end))));
            const QPointF corner = row->mapToScene(QPointF(0, 0));
            if (QQuickItem* const next = rowAt(index + 1)) {
                // The color of a row below the pointer is over the ground of its neighbors.
                // The pointer can be there already from the case before, and then no move comes.
                QTest::mouseMove(window, QPoint(1, 1));
                QTest::mouseMove(window, next->mapToScene(QPointF(next->width() / 2, next->height() / 2)).toPoint());
                QTRY_VERIFY(next->property("hovered").toBool());
                QVERIFY(row->z() > next->z());
            }
            QQuickItem* const background = row->property("background").value<QQuickItem*>();
            QVERIFY(background != nullptr);
            QColor color;
            for (const QQuickItem* const part : background->childItems()) {
                if (part->property("around").isValid()) {
                    QVERIFY(part->isVisible());
                    color = QQmlProperty::read(part, QStringLiteral("border.color"), qmlEngine(page)).value<QColor>();
                }
            }
            QVERIFY(color.isValid());
            QTest::qWait(200); // The tint of the hover ends.
            const QImage shot = window->grabWindow();
            if (!shotDir.isEmpty()) {
                QVERIFY(QDir().mkpath(shotDir));
                QVERIFY(shot.save(QStringLiteral("%1/ring-%2-%3.png")
                                      .arg(shotDir)
                                      .arg(index)
                                      .arg(isDark ? QStringLiteral("dark") : QStringLiteral("light"))));
            }
            const qreal middleX = corner.x() + row->width() / 2;
            const qreal middleY = corner.y() + row->height() / 2;
            const QString where = QStringLiteral("row %1: %2").arg(index);
            QVERIFY2(isRing(shot, {corner.x() - 3, middleY}, color), qPrintable(where.arg(QLatin1String("left"))));
            QVERIFY2(isRing(shot, {corner.x() + row->width() + 2, middleY}, color),
                     qPrintable(where.arg(QLatin1String("right"))));
            QVERIFY2(isRing(shot, {middleX, corner.y() - 3}, color), qPrintable(where.arg(QLatin1String("top"))));
            QVERIFY2(isRing(shot, {middleX, corner.y() + row->height() + 2}, color),
                     qPrintable(where.arg(QLatin1String("bottom"))));
        }

        // The list clips only while a row is over the others.
        QVERIFY(!list->clip());
        QQuickItem* const row = rowAt(0);
        row->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(row->mapToItem(page, QPointF(0, 0)).y() >= 0.0);
        const QPoint start = row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
        QVERIFY(!list->clip());
        for (int step = 1; step <= 6; ++step) {
            QTest::mouseMove(window, start + QPoint(0, step * 10));
        }
        QVERIFY(row->property("isDraggingRow").toBool());
        QVERIFY(list->clip());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(0, 60));
        QVERIFY(list->clip());
        QTRY_VERIFY(!list->clip());

        // A row that goes away during its drag does not leave the clip on.
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
        for (int step = 1; step <= 6; ++step) {
            QTest::mouseMove(window, start + QPoint(0, step * 10));
        }
        QVERIFY(list->clip());
        QVERIFY(QMetaObject::invokeMethod(page, "rebuildModel"));
        QTRY_VERIFY(!list->clip());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(0, 60));
    }

    // A row that is held at the edge of the view scrolls the page, and it stays below the pointer.
    void orderingPage_scrollsAtTheEdgeDuringADrag()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* ctrl = h.controller(QStringLiteral("priority"));
        QVERIFY(ctrl != nullptr);

        QQmlEngine engine;
        std::unique_ptr<QObject> winObj =
            createWindowHost(engine, h.qmlSource(QStringLiteral("priority")), ctrl, &h.app, true);
        QVERIFY(winObj != nullptr);
        QQuickWindow* window = nullptr;
        QQuickItem* priorityPage = nullptr;
        QVERIFY(waitReady(winObj.get(), window, priorityPage));
        if (QTest::currentTestFailed()) {
            return;
        }
        QQuickItem* page = findVisualChild(priorityPage, QStringLiteral("orderingPage"));
        QVERIFY(page != nullptr);
        // The list must be longer than the view.
        window->resize(1000, 400);
        QTRY_VERIFY(page->property("contentHeight").toReal() > page->height() + 200.0);

        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = findVisualChild(page, QStringLiteral("orderingRow_0"))) != nullptr);
        const QString name = row->property("itemName").toString();
        const QPoint start = row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint();
        const QPoint edge(start.x(), page->mapToScene(QPointF(0, page->height())).toPoint().y() - 8);
        const auto rowCenter = [&] {
            return row->mapToScene(QPointF(0, row->height() / 2)).y();
        };
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
        for (int step = 1; step <= 6; ++step) {
            QTest::mouseMove(window, start + (edge - start) * step / 6);
        }
        // The pointer does not move now.
        const qreal highest = page->property("contentHeight").toReal() - page->height();
        QTRY_COMPARE(page->property("contentY").toReal(), highest);
        const QObject* const edgeScroll = page->findChild<QObject*>(QStringLiteral("edgeScroll"));
        QVERIFY(edgeScroll != nullptr);
        QVERIFY(!edgeScroll->property("running").toBool());

        // Away from the edge the page rests, and the row is below the pointer.
        const QPoint middle(start.x(), page->mapToScene(QPointF(0, page->height() / 2)).toPoint().y());
        QTest::mouseMove(window, middle);
        QVERIFY(qAbs(rowCenter() - middle.y()) <= 1.0);
        QTest::qWait(100);
        QCOMPARE(page->property("contentY").toReal(), highest);

        // The top edge brings the page back.
        const QPoint top(start.x(), page->mapToScene(QPointF(0, 0)).toPoint().y() + 8);
        QTest::mouseMove(window, top);
        QTRY_COMPARE(page->property("contentY").toReal(), -page->property("topMargin").toReal());

        // A drag that starts at the lower edge and goes up does not scroll down.
        QTest::mouseMove(window, edge);
        QTRY_COMPARE(page->property("contentY").toReal(), highest);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, edge);
        QCOMPARE(row->property("itemName").toString(), name);
        const int last = row->property("index").toInt();
        QVERIFY(findVisualChild(page, QStringLiteral("orderingRow_%1").arg(last + 1)) == nullptr);
        QVERIFY(page->setProperty("contentY", 0.0));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, edge);
        for (int step = 1; step <= 3; ++step) {
            QTest::mouseMove(window, edge - QPoint(0, step * 8));
        }
        const auto draggedRow = [&]() -> QQuickItem* {
            for (int i = 0; i <= last; ++i) {
                QQuickItem* const item = findVisualChild(page, QStringLiteral("orderingRow_%1").arg(i));
                if (item != nullptr && item->property("isDraggingRow").toBool()) {
                    return item;
                }
            }
            return nullptr;
        };
        QVERIFY(draggedRow() != nullptr);
        QTest::qWait(100);
        QCOMPARE(page->property("contentY").toReal(), 0.0);

        // A new model ends the drag, and the page does not scroll any more.
        QTest::mouseMove(window, edge);
        QTest::mouseMove(window, edge + QPoint(0, 4));
        QTRY_VERIFY(page->property("contentY").toReal() > 0.0);
        QVERIFY(QMetaObject::invokeMethod(page, "rebuildModel"));
        QVERIFY(draggedRow() == nullptr);
        const qreal rest = page->property("contentY").toReal();
        QTest::qWait(100);
        QCOMPARE(page->property("contentY").toReal(), rest);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, edge);
    }

    void renderScreenshots_darkAndLight()
    {
        const QString shotDir = qEnvironmentVariable("PHASE57_W3E_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QVERIFY(QDir().mkpath(shotDir));
        }

        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const auto savePath = [&](const QString& fileName) -> QString {
            return shotDir.isEmpty() ? QString() : (shotDir + QLatin1Char('/') + fileName);
        };

        // 1. Layouts browser (dark + light, fresh windows so Theme.scheme starts settled)
        for (const bool dark : {true, false}) {
            QObject* ctrl = h.controller(QStringLiteral("snapping-layouts"));
            QVERIFY(ctrl != nullptr);
            std::unique_ptr<QObject> winObj =
                createWindowHost(engine, h.qmlSource(QStringLiteral("snapping-layouts")), ctrl, &h.app, dark);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));
            if (QTest::currentTestFailed()) {
                return;
            }
            capturePage(window,
                        savePath(dark ? QStringLiteral("layouts-browser-dark.png")
                                      : QStringLiteral("layouts-browser-light.png")));
            if (QTest::currentTestFailed()) {
                return;
            }

            // 2. New Layout Dialog open over Layouts browser (dark + light)
            QObject* newLayoutDialog = findObjectChild(page, QStringLiteral("newLayoutDialog"));
            QVERIFY(newLayoutDialog != nullptr);
            QObject* dialogPopup = findObjectChild(newLayoutDialog, QStringLiteral("newLayoutDialogPopup"));
            QVERIFY(dialogPopup != nullptr);
            QMetaObject::invokeMethod(newLayoutDialog, "open");
            QTRY_VERIFY(dialogPopup->property("opened").toBool());
            QQuickItem* dialogCard = dialogPopup->property("contentItem").value<QQuickItem*>();
            QVERIFY(dialogCard != nullptr);
            for (const QString& tpl : {QStringLiteral("custom"), QStringLiteral("columns"), QStringLiteral("rows"),
                                       QStringLiteral("grid"), QStringLiteral("priority"), QStringLiteral("focus")}) {
                QQuickItem* loader = nullptr;
                QTRY_VERIFY((loader = findVisualChild(dialogCard, QStringLiteral("templateCardPreviewLoader_") + tpl))
                            != nullptr);
                QTRY_VERIFY(loader->property("item").value<QQuickItem*>() != nullptr);
                QTRY_VERIFY(loader->width() >= 24 && loader->height() >= 24);
            }
            capturePage(window,
                        savePath(dark ? QStringLiteral("new-layout-dialog-dark.png")
                                      : QStringLiteral("new-layout-dialog-light.png")));
            if (QTest::currentTestFailed()) {
                return;
            }
            QMetaObject::invokeMethod(newLayoutDialog, "close");
            QTRY_VERIFY(!dialogPopup->property("opened").toBool());
        }

        // 3. Priority / Ordering page (dark + light)
        for (const bool dark : {true, false}) {
            QObject* ctrl = h.controller(QStringLiteral("priority"));
            QVERIFY(ctrl != nullptr);
            std::unique_ptr<QObject> winObj =
                createWindowHost(engine, h.qmlSource(QStringLiteral("priority")), ctrl, &h.app, dark);
            QVERIFY(winObj != nullptr);
            QQuickWindow* window = nullptr;
            QQuickItem* page = nullptr;
            QVERIFY(waitReady(winObj.get(), window, page));
            if (QTest::currentTestFailed()) {
                return;
            }
            capturePage(
                window,
                savePath(dark ? QStringLiteral("ordering-page-dark.png") : QStringLiteral("ordering-page-light.png")));
            if (QTest::currentTestFailed()) {
                return;
            }
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementLayoutsOrderingPages)
#include "test_placement_layouts_ordering_pages.moc"
