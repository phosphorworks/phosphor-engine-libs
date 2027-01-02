// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3g-1 ported match-expression, action-list,
// and window-picker QML components of `placement.so` (Phosphor.Design +
// Phosphor.Style, zero Kirigami, zero QtQuick.Controls, zero
// Phosphor.Components, zero PhosphorMotionAnimation):
//   * Static source purity across the ported files
//   * MatchValueCombo: case-insensitive selection, placeholder, raw fallback,
//     picked signal only on real change
//   * WindowPickerDialog: filtering, click & keyboard selection, empty state,
//     timed-out pinned error banner, strict clamping on small host, Escape
//     dismissal, and focus restoration
//   * MatchLeafEditor & MatchExpressionEditor: leaf-root promotion, composite
//     kind switch, nested add/remove, field-switch seeding, string/number
//     (with focused SpinBox external reset)/bool/screen/desktop/zone pickers,
//     and WindowPickerDialog wiring
//   * ActionListEditor, ActionRow, ActionParamEditors & ActionParamPickers:
//     append/remove, type-switch default seeding, incompatibility chip,
//     string/number/percent/bool/color (accent reset)/enum/zoneOrdinals/
//     zoneNames/screenId/virtualDesktop/workspaceName/scrollingTemplate/
//     animationEvent/curveEditor
//   * ActionPresetEditor & ActionShaderParamsEditor: preset bridge sync,
//     missing preset fallback, effectiveParams merge, randomize & reset
//   * MatchExpressionView & ActionListView: read-only tree summaries and
//     dark/light Canvas repaint
//   * Offscreen software rendering of dark + light screenshots (exported via
//     PHOSPHOR_RENDER_DIR)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/PageController.h>

#include <QCoreApplication>
#include <QDir>
#include <QFontMetricsF>
#include <QImage>
#include <QKeyEvent>
#include <QMetaObject>
#include <QJSValue>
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

#include <algorithm>
#include <memory>
#include <string_view>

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

QList<QQuickItem*> findAllVisualChildren(QQuickItem* node, const QString& objectName)
{
    QList<QQuickItem*> out;
    if (node == nullptr) {
        return out;
    }
    if (node->objectName() == objectName) {
        out.append(node);
    }
    for (QQuickItem* child : node->childItems()) {
        out.append(findAllVisualChildren(child, objectName));
    }
    return out;
}

QQuickItem* findTextItem(QQuickItem* node, const QString& text)
{
    if (node == nullptr) {
        return nullptr;
    }
    if (node->inherits("QQuickText") && node->property("text").toString() == text) {
        return node;
    }
    for (QQuickItem* child : node->childItems()) {
        if (QQuickItem* found = findTextItem(child, text)) {
            return found;
        }
    }
    return nullptr;
}

std::unique_ptr<QObject> createQmlObject(QQmlEngine& engine, const QByteArray& qml, const QString& url,
                                         const QVariantMap& initialProps = {})
{
    QQmlComponent comp(&engine);
    comp.setData(qml, QUrl(url));
    if (!comp.isReady()) {
        qWarning().noquote() << comp.errorString();
        return nullptr;
    }
    std::unique_ptr<QObject> obj(initialProps.isEmpty() ? comp.create()
                                                        : comp.createWithInitialProperties(initialProps));
    if (!obj) {
        qWarning().noquote() << comp.errorString();
    }
    return obj;
}

/// The Rules page in a window, with the editor dialogs that the page owns. The
/// page goes away before its window.
struct RulesPageHost
{
    std::unique_ptr<QObject> window;
    std::unique_ptr<QObject> page;

    QQuickWindow* quickWindow() const
    {
        return qobject_cast<QQuickWindow*>(window.get());
    }
    QQuickItem* overlay() const
    {
        return window->property("overlayItem").value<QQuickItem*>();
    }
    /// Runs the layouts that wait for the next frame.
    void settle() const
    {
        quickWindow()->grabWindow();
    }
    /// An item below @p root, or below the overlay, that the user can see.
    QQuickItem* shown(const QString& objectName) const
    {
        const auto items = findAllVisualChildren(overlay(), objectName);
        for (QQuickItem* item : items) {
            if (item->isVisible()) {
                return item;
            }
        }
        return nullptr;
    }
    void click(const QQuickItem* item) const
    {
        settle();
        const QPointF center = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        QTest::mouseClick(quickWindow(), Qt::LeftButton, Qt::NoModifier, center.toPoint());
    }
};

RulesPageHost createRulesPageHost(ModuleHarness& h, QQmlEngine& engine)
{
    RulesPageHost host;
    host.window = createQmlObject(engine, QByteArrayLiteral(R"(
        import QtQuick
        import QtQuick.Templates as T
        import Phosphor.Design
        import Phosphor.Style as Style
        Style.ApplicationWindow {
            readonly property Item overlayItem: T.Overlay.overlay
            width: 1000
            height: 900
            visible: true
            Component.onCompleted: Motion.reduced = true
        }
    )"),
                                  QStringLiteral("qrc:/test/RulesPageHost.qml"));
    QQmlComponent comp(&engine, h.qmlSource(QStringLiteral("rules")));
    host.page.reset(comp.createWithInitialProperties({
        {QStringLiteral("controller"), QVariant::fromValue(h.controller(QStringLiteral("rules")))},
        {QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&h.app)},
    }));
    auto* page = qobject_cast<QQuickItem*>(host.page.get());
    if (page == nullptr || host.window == nullptr) {
        qWarning().noquote() << comp.errorString();
        return host;
    }
    page->setParentItem(host.quickWindow()->contentItem());
    page->setSize(QSizeF(1000, 900));
    return host;
}

QVariantMap ruleWithNestedConditionAndCurve()
{
    const QVariantMap leaf{{QStringLiteral("field"), QStringLiteral("appId")},
                           {QStringLiteral("op"), QStringLiteral("equals")},
                           {QStringLiteral("value"), QStringLiteral("firefox")}};
    const QVariantMap nested{{QStringLiteral("any"), QVariantList{leaf}}};
    const QVariantMap curveAction{{QStringLiteral("type"), QStringLiteral("overrideAnimationCurve")},
                                  {QStringLiteral("event"), QStringLiteral("window.appearance.open")},
                                  {QStringLiteral("curve"), QStringLiteral("0.33,1.00,0.68,1.00")}};
    return QVariantMap{{QStringLiteral("id"), QStringLiteral("{11111111-1111-1111-1111-111111111111}")},
                       {QStringLiteral("name"), QStringLiteral("Test")},
                       {QStringLiteral("enabled"), true},
                       {QStringLiteral("priority"), 1},
                       {QStringLiteral("match"), QVariantMap{{QStringLiteral("all"), QVariantList{nested}}}},
                       {QStringLiteral("actions"), QVariantList{curveAction}}};
}

/// Whether @p popup is above @p dialog.
bool isPopupAbove(const RulesPageHost& host, QObject* popup, QObject* dialog)
{
    const auto popupItem = [](QObject* object) {
        auto* content = object->property("contentItem").value<QQuickItem*>();
        return content != nullptr ? content->parentItem() : nullptr;
    };
    const QQuickItem* above = popupItem(popup);
    const QQuickItem* below = popupItem(dialog);
    const auto items = host.overlay()->childItems();
    const auto indexOf = [&items](const QQuickItem* item) {
        return std::ranges::find(items, item) - items.begin();
    };
    if (above == nullptr || below == nullptr || indexOf(above) == items.size() || indexOf(below) == items.size()) {
        return false;
    }
    return above->z() > below->z()
        || (qFuzzyCompare(above->z() + 1.0, below->z() + 1.0) && indexOf(above) > indexOf(below));
}

/// Opens the grouped vocabulary picker of @p button and clicks the item with
/// @p itemId. The click has to reach the popup above any parent dialog.
void pickVocabItemByClick(const RulesPageHost& host, QQuickItem* button, const QString& itemId)
{
    QObject* popup = button->property("popup").value<QObject*>();
    QVERIFY(popup != nullptr);
    QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
    QTRY_VERIFY(popup->property("opened").toBool());
    // Filter to the target id so it scrolls to the top of the popup viewport.
    popup->setProperty("searchText", itemId);
    QQuickItem* entry = nullptr;
    QTRY_VERIFY((entry = host.shown(QStringLiteral("vocabPickerItem_") + itemId)) != nullptr);
    host.click(entry);
    QTRY_VERIFY2(!popup->property("visible").toBool(), "The click did not reach the vocabulary picker popup");
}

/// Opens the popup of the combo box @p combo and clicks its row @p row. The
/// click has to reach the popup, so a dialog above it fails the test.
void pickComboRowByClick(const RulesPageHost& host, QQuickItem* combo, int row)
{
    QObject* popup = combo->property("popup").value<QObject*>();
    QVERIFY(popup != nullptr);
    QVERIFY(QMetaObject::invokeMethod(popup, "open"));
    QTRY_VERIFY(popup->property("opened").toBool());
    auto* list = popup->property("contentItem").value<QQuickItem*>();
    QVERIFY(list != nullptr);
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, row), Q_ARG(int, 0)));
    QQuickItem* delegate = nullptr;
    QTRY_VERIFY(QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, delegate), Q_ARG(int, row))
                && delegate != nullptr && delegate->height() > 0);
    host.click(delegate);
    QTRY_VERIFY2(!popup->property("visible").toBool(), "The click did not reach the popup of the combo box");
    QCOMPARE(combo->property("currentIndex").toInt(), row);
}

} // namespace

class TestPlacementRulesEditors : public QObject
{
    Q_OBJECT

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

    /// A host creates the Rules page first and puts it into a window after
    /// that. The window picker of the page then moves to the overlay of the
    /// window and centers there, with no binding loop.
    void rulesPage_windowPickerFollowsTheWindowOfThePage()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* controller = h.controller(QStringLiteral("rules"));
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        QQmlComponent comp(&engine, h.qmlSource(QStringLiteral("rules")));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));
        std::unique_ptr<QObject> pageObj(comp.createWithInitialProperties({
            {QStringLiteral("controller"), QVariant::fromValue(controller)},
            {QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&h.app)},
        }));
        QVERIFY2(pageObj != nullptr, qPrintable(comp.errorString()));
        auto* page = qobject_cast<QQuickItem*>(pageObj.get());
        QVERIFY(page != nullptr);

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Templates as T
            import Phosphor.Style as Style
            Style.ApplicationWindow {
                readonly property Item overlayItem: T.Overlay.overlay
                width: 1000
                height: 700
                visible: true
            }
        )");
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/RulesPageHost.qml"));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        // The page goes away before its window.
        const auto detachPage = qScopeGuard([&pageObj] {
            pageObj.reset();
        });
        page->setParentItem(window->contentItem());
        page->setSize(QSizeF(800, 600));
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* overlay = winObj->property("overlayItem").value<QQuickItem*>();
        QVERIFY(overlay != nullptr);
        QObject* picker = page->findChild<QObject*>(QStringLiteral("windowPickerDialog"));
        QVERIFY(picker != nullptr);
        QTRY_COMPARE(picker->property("parent").value<QQuickItem*>(), overlay);

        QVERIFY(QMetaObject::invokeMethod(picker, "openForApps"));
        QTRY_VERIFY(picker->property("opened").toBool());
        QCOMPARE(picker->property("width").toReal(), 480.0);
        QCOMPARE(picker->property("x").toReal(), (overlay->width() - 480.0) / 2);
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_VERIFY(!picker->property("visible").toBool());
    }

    /// Popups opened from the wizard's step-2 editor (window picker, operator
    /// combo, curve editor, tooltip, action vocabulary picker, discard confirm)
    /// open above the wizard dialog and receive pointer clicks.
    void addRuleWizard_popupsOpenAboveTheDialog()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(host.quickWindow()));

        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen",
                                          Q_ARG(QVariant, QVariant(ruleWithNestedConditionAndCurve()))));

        // The window picker, which belongs to the page and not to the dialog.
        QTRY_VERIFY(host.shown(QStringLiteral("pickWindowButton")) != nullptr);
        QObject* picker = host.page->findChild<QObject*>(QStringLiteral("windowPickerDialog"));
        QVERIFY(picker != nullptr);
        QVERIFY(QMetaObject::invokeMethod(host.shown(QStringLiteral("pickWindowButton")), "clicked"));
        QTRY_VERIFY(picker->property("opened").toBool());
        picker->setProperty("windowList",
                            QVariantList{QVariantMap{{QStringLiteral("appName"), QStringLiteral("kitty")},
                                                     {QStringLiteral("windowClass"), QStringLiteral("kitty")},
                                                     {QStringLiteral("caption"), QStringLiteral("Terminal")}}});
        QTRY_VERIFY(host.shown(QStringLiteral("windowPickerRow_0")) != nullptr);
        host.click(host.shown(QStringLiteral("windowPickerRow_0")));
        QTRY_VERIFY2(!picker->property("visible").toBool(), "The click did not reach the window picker");
        QTRY_VERIFY(host.shown(QStringLiteral("matchStringValueField")) != nullptr);
        QTRY_COMPARE(host.shown(QStringLiteral("matchStringValueField"))->property("text").toString(),
                     QStringLiteral("kitty"));

        // A dropdown of a condition in a nested group.
        QTRY_VERIFY(host.shown(QStringLiteral("matchOperatorCombo")) != nullptr);
        pickComboRowByClick(host, host.shown(QStringLiteral("matchOperatorCombo")), 1);
        if (QTest::currentTestFailed()) {
            return;
        }

        // The curve editor, which also belongs to the page.
        QTRY_VERIFY(host.shown(QStringLiteral("actionCurvePickerButton")) != nullptr);
        QObject* curveEditor = host.page->findChild<QObject*>(QStringLiteral("curveDialog"));
        QVERIFY(curveEditor != nullptr);
        QVERIFY(QMetaObject::invokeMethod(host.shown(QStringLiteral("actionCurvePickerButton")), "clicked"));
        QTRY_VERIFY(curveEditor->property("opened").toBool());
        QCOMPARE(curveEditor->property("parent").value<QQuickItem*>(), host.overlay());
        QQuickItem* savePreset = host.shown(QStringLiteral("saveAsPresetButton"));
        QVERIFY(savePreset != nullptr);
        host.click(savePreset);
        QTRY_VERIFY2(curveEditor->property("_savingPreset").toBool(), "The click did not reach the curve editor");
        QCOMPARE(curveEditor->property("unset").toBool(), false);
        QVERIFY(QMetaObject::invokeMethod(curveEditor, "close"));
        QTRY_VERIFY(!curveEditor->property("visible").toBool());

        // The action shows a default curve while it has none. Apply gives it this curve.
        for (const QString& stored : {QString(), QStringLiteral("spring:none")}) {
            QSignalSpy applied(curveEditor, SIGNAL(applied(QString)));
            const QVariantMap config{{QStringLiteral("eventLabel"), QString()},
                                     {QStringLiteral("stored"), stored},
                                     {QStringLiteral("timingMode"), stored.isEmpty() ? 0 : 1},
                                     {QStringLiteral("easingCurve"), QStringLiteral("0.33,1.00,0.68,1.00")},
                                     {QStringLiteral("springOmega"), 12.0},
                                     {QStringLiteral("springZeta"), 0.8},
                                     {QStringLiteral("duration"), 300}};
            QVERIFY(QMetaObject::invokeMethod(curveEditor, "openFor", Q_ARG(QVariant, QVariant(config))));
            QTRY_VERIFY(curveEditor->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(curveEditor->property("contentItem").value<QQuickItem*>(), "accepted"));
            QTRY_VERIFY(!curveEditor->property("visible").toBool());
            QCOMPARE(applied.size(), 1);
        }

        // A tooltip of an action row.
        QTRY_VERIFY(host.shown(QStringLiteral("removeActionButton")) != nullptr);
        QQuickItem* remove = host.shown(QStringLiteral("removeActionButton"));
        remove->forceActiveFocus(Qt::TabFocusReason);
        QObject* tip = nullptr;
        for (QObject* child : remove->findChildren<QObject*>()) {
            if (child->inherits("QQuickToolTip")) {
                tip = child;
            }
        }
        QVERIFY(tip != nullptr);
        QTRY_VERIFY(tip->property("visible").toBool());
        QVERIFY(isPopupAbove(host, tip, wizard));

        // The grouped searchable action picker on an action row.
        QTRY_VERIFY(host.shown(QStringLiteral("actionTypeCombo")) != nullptr);
        pickVocabItemByClick(host, host.shown(QStringLiteral("actionTypeCombo")), QStringLiteral("float"));
        if (QTest::currentTestFailed()) {
            return;
        }

        // The question before the dialog drops the edits.
        QVERIFY(QMetaObject::invokeMethod(wizard, "_requestDiscard", Q_ARG(bool, false)));
        QObject* question = wizard->findChild<QObject*>(QStringLiteral("discardNewRuleQuestion"));
        QVERIFY(question != nullptr);
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(wizard->property("visible").toBool());
        QVERIFY(isPopupAbove(host, question, wizard));
    }

    /// Escape asks before it drops an edit in AddRuleWizard step 2, and Escape
    /// in the question keeps the wizard. With no edit it closes cleanly.
    void addRuleWizard_escapeAsksBeforeItDropsAnEdit()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));
        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        const QVariant rule(ruleWithNestedConditionAndCurve());

        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen", Q_ARG(QVariant, rule)));
        QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
        QTRY_VERIFY(!wizard->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen", Q_ARG(QVariant, rule)));
        QObject* question = wizard->findChild<QObject*>(QStringLiteral("discardNewRuleQuestion"));
        QVERIFY(question != nullptr);
        QQuickItem* name = host.shown(QStringLiteral("ruleNameField"));
        QVERIFY(name != nullptr);
        host.click(name);
        QTRY_VERIFY(name->hasActiveFocus());
        // Return commits the name and saves nothing.
        QSignalSpy saved(wizard, SIGNAL(ruleSaved(QVariant)));
        QTest::keyClick(host.quickWindow(), Qt::Key_X);
        QTest::keyClick(host.quickWindow(), Qt::Key_Return);
        QCOMPARE(saved.count(), 0);
        QVERIFY(wizard->property("opened").toBool());
        QTest::keyClick(host.quickWindow(), Qt::Key_Y);

        QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
        QTRY_VERIFY(question->property("opened").toBool());
        QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
        QTRY_VERIFY(!question->property("visible").toBool());
        QVERIFY(wizard->property("opened").toBool());

        QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
        QTRY_VERIFY(question->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(question, "accepted"));
        QTRY_VERIFY(!wizard->property("visible").toBool());
        QCOMPARE(saved.count(), 0);
    }

    /// Escape in a picker of the page closes the picker, and the wizard below
    /// it keeps the edit and asks nothing.
    void addRuleWizard_escapeInAPickerStaysThere_data()
    {
        QTest::addColumn<QString>("pickerName");
        QTest::newRow("color") << QStringLiteral("colorPicker");
        QTest::newRow("curve") << QStringLiteral("curvePicker");
        QTest::newRow("window") << QStringLiteral("windowPicker");
        QTest::newRow("dropdown") << QString();
    }
    void addRuleWizard_escapeInAPickerStaysThere()
    {
        QFETCH(QString, pickerName);
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));
        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen",
                                          Q_ARG(QVariant, QVariant(ruleWithNestedConditionAndCurve()))));
        QTRY_VERIFY(host.shown(QStringLiteral("matchFieldCombo")) != nullptr);
        QObject* question = wizard->findChild<QObject*>(QStringLiteral("discardNewRuleQuestion"));
        QVERIFY(question != nullptr);

        QObject* picker = nullptr;
        QQuickItem* colorSwatch = nullptr;
        if (pickerName == QLatin1String("colorPicker")) {
            QVariantMap colorRule = ruleWithNestedConditionAndCurve();
            colorRule[QStringLiteral("actions")] =
                QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("setBorderColorActive")},
                                         {QStringLiteral("value"), QStringLiteral("#FF3B82F6")}}};
            QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen", Q_ARG(QVariant, QVariant(colorRule))));
            QTRY_VERIFY((colorSwatch = host.shown(QStringLiteral("actionColorSwatchButton"))) != nullptr);
            QVERIFY(host.page->findChild<QObject*>(QStringLiteral("ruleColorDialog")) == nullptr);
            QCOMPARE(colorSwatch->property("picker").toBool(), true);
            host.click(colorSwatch);
            QTRY_VERIFY(colorSwatch->property("open").toBool());
            host.settle();
            // In-window ColorPicker popup: no separate native ColorDialog window.
            QWindow* mainWindow = host.quickWindow();
            const auto windows = QGuiApplication::topLevelWindows();
            const auto extraVisible = std::ranges::find_if(windows, [mainWindow](const QWindow* window) {
                return window != mainWindow && window->isVisible();
            });
            QVERIFY(extraVisible == windows.end());

            QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
            QTRY_VERIFY(!colorSwatch->property("open").toBool());
            QVERIFY(wizard->property("opened").toBool());
            QVERIFY(!question->property("visible").toBool());

            // The next Escape is for the wizard, which has no edit.
            QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
            QTRY_VERIFY(!wizard->property("visible").toBool());
            return;
        }
        if (pickerName.isEmpty()) {
            picker = host.shown(QStringLiteral("matchFieldCombo"))->property("popup").value<QObject*>();
        } else {
            auto* settings = wizard->property("appSettings").value<QObject*>();
            QVERIFY(settings != nullptr);
            picker = settings->property(pickerName.toLatin1().constData()).value<QObject*>();
        }
        QVERIFY(picker != nullptr);
        if (pickerName.isEmpty()) {
            host.click(host.shown(QStringLiteral("matchFieldCombo")));
        } else {
            QVERIFY(QMetaObject::invokeMethod(picker, "open"));
        }
        QTRY_VERIFY(picker->property("visible").toBool());
        host.settle();
        QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
        QTRY_VERIFY(!picker->property("visible").toBool());
        QVERIFY(wizard->property("opened").toBool());
        QVERIFY(!question->property("visible").toBool());

        // The next Escape is for the wizard, which has no edit.
        host.quickWindow()->requestActivate();
        QVERIFY(QTest::qWaitForWindowFocused(host.quickWindow()));
        QTest::keyClick(host.quickWindow(), Qt::Key_Escape);
        QTRY_VERIFY(!wizard->property("visible").toBool());
    }

    /// The first step needs a starting point. Next opens the editor of its
    /// rule, and Back returns to the tiles.
    void addRuleWizard_goesFromTheTileToTheEditorAndBack()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));
        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(!wizard->property("acceptEnabled").toBool());

        QTRY_VERIFY(host.shown(QStringLiteral("ruleStart_floatApp")) != nullptr);
        host.click(host.shown(QStringLiteral("ruleStart_floatApp")));
        QTRY_VERIFY(wizard->property("acceptEnabled").toBool());
        QCOMPARE(wizard->property("currentStep").toInt(), 0);
        QTRY_VERIFY(host.shown(QStringLiteral("accept")) != nullptr);
        host.click(host.shown(QStringLiteral("accept")));
        QTRY_COMPARE(wizard->property("currentStep").toInt(), 1);
        QTRY_VERIFY(host.shown(QStringLiteral("actionTypeCombo")) != nullptr);
        QVERIFY(host.shown(QStringLiteral("ruleStart_floatApp")) == nullptr);
        // The condition has no value yet.
        QVERIFY(!wizard->property("acceptEnabled").toBool());
        // A click showed no focus ring, so the card shows none.
        QQuickItem* card = host.shown(QStringLiteral("ruleDialogCard"));
        QVERIFY(card != nullptr);
        QVERIFY(card->hasActiveFocus());
        QVERIFY(!card->property("visualFocus").toBool());

        // A button that shows the ring hands it on.
        QQuickItem* cancel = host.shown(QStringLiteral("reject"));
        QVERIFY(cancel != nullptr);
        cancel->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(QMetaObject::invokeMethod(wizard, "_requestDiscard", Q_ARG(bool, true)));
        QTRY_COMPARE(wizard->property("currentStep").toInt(), 0);
        QVERIFY(card->hasActiveFocus());
        QVERIFY(card->property("visualFocus").toBool());
        QTRY_VERIFY(host.shown(QStringLiteral("ruleStart_floatApp")) != nullptr);
    }

    /// The fields of a condition and of the zone names show a name of a normal
    /// length, also in the smallest window and with a larger text.
    void addRuleWizard_textFieldsShowAName_data()
    {
        QTest::addColumn<QSize>("windowSize");
        QTest::addColumn<qreal>("textScale");
        QTest::newRow("normal") << QSize(1000, 900) << 1.0;
        QTest::newRow("smallest window") << QSize(520, 420) << 1.0;
        QTest::newRow("smallest window, larger text") << QSize(520, 420) << 1.3;
    }
    void addRuleWizard_textFieldsShowAName()
    {
        QFETCH(QSize, windowSize);
        QFETCH(qreal, textScale);
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QObject* metrics = engine.singletonInstance<QObject*>("Phosphor.Design", "Metrics");
        QVERIFY(metrics != nullptr);
        QVERIFY(metrics->setProperty("textScale", textScale));
        host.quickWindow()->resize(windowSize);
        qobject_cast<QQuickItem*>(host.page.get())->setSize(windowSize);
        QVERIFY(QTest::qWaitForWindowExposed(host.quickWindow()));

        QVariantMap rule = ruleWithNestedConditionAndCurve();
        rule[QStringLiteral("actions")] =
            QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("snapToZone")},
                                     {QStringLiteral("zones"), QVariantList{1}},
                                     {QStringLiteral("zoneNames"), QVariantList{QStringLiteral("Terminal")}}}};
        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen", Q_ARG(QVariant, QVariant(rule))));
        QTRY_VERIFY(host.shown(QStringLiteral("actionZoneNamesField")) != nullptr);
        host.settle();
        // The value of the condition has the same room.
        for (const char* name : {"actionZoneNamesField", "matchStringValueField"}) {
            QQuickItem* field = host.shown(QString::fromLatin1(name));
            QVERIFY2(field != nullptr, name);
            const QFontMetricsF text(field->property("font").value<QFont>());
            const qreal room =
                field->width() - field->property("leftPadding").toReal() - field->property("rightPadding").toReal();
            QVERIFY2(room >= text.horizontalAdvance(QStringLiteral("Editor, Terminal")),
                     qPrintable(QStringLiteral("%1: %2").arg(QString::fromLatin1(name)).arg(room)));
        }

        // Nothing of the row is outside the card.
        QQuickItem* card = host.shown(QStringLiteral("ruleDialogCard"));
        QVERIFY(card != nullptr);
        for (const char* name : {"actionZoneNamesField", "actionZoneNameAddCombo", "removeActionButton",
                                 "matchStringValueField", "pickWindowButton", "removeConditionButton"}) {
            QQuickItem* item = host.shown(QString::fromLatin1(name));
            QVERIFY2(item != nullptr, name);
            QVERIFY2(item->width() > 0, name);
            QVERIFY2(item->mapToItem(card, QPointF(item->width(), 0)).x() <= card->width(), name);
        }
        QVERIFY(card->height() <= windowSize.height());
        QVERIFY(metrics->setProperty("textScale", 1.0));
    }

    /// The dropdowns of a condition show their text when the row has room,
    /// also when a long hint is below the value.
    void addRuleWizard_operatorShowsItsText()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(host.quickWindow()));

        QVariantMap rule = ruleWithNestedConditionAndCurve();
        rule[QStringLiteral("match")] = QVariantMap{{QStringLiteral("field"), QStringLiteral("appId")},
                                                    {QStringLiteral("op"), QStringLiteral("appIdMatches")},
                                                    {QStringLiteral("value"), QStringLiteral("firefox")}};
        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen", Q_ARG(QVariant, QVariant(rule))));
        QTRY_VERIFY(host.shown(QStringLiteral("matchOperatorCombo")) != nullptr);
        host.settle();
        for (const char* name : {"matchFieldCombo", "matchOperatorCombo"}) {
            const QQuickItem* combo = host.shown(QString::fromLatin1(name));
            QVERIFY2(combo != nullptr, name);
            const auto* text = combo->property("contentItem").value<QQuickItem*>();
            QVERIFY2(text != nullptr, name);
            QVERIFY2(text->property("truncated").isValid(), name);
            QVERIFY2(!text->property("truncated").toBool(), qPrintable(text->property("text").toString()));
        }
    }

    /// Clearing the match value disables Add rule immediately, and Accept does
    /// nothing while the rule is incomplete.
    void addRuleWizard_doesNotSaveAnIncompleteRule()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));

        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen",
                                          Q_ARG(QVariant, QVariant(ruleWithNestedConditionAndCurve()))));
        QTRY_VERIFY(host.shown(QStringLiteral("matchStringValueField")) != nullptr);
        QTRY_VERIFY(wizard->property("acceptEnabled").toBool());
        host.click(host.shown(QStringLiteral("matchStringValueField")));
        QTRY_VERIFY(host.shown(QStringLiteral("matchStringValueField"))->hasActiveFocus());
        QTest::keyClick(host.quickWindow(), Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(host.quickWindow(), Qt::Key_Delete);
        QVERIFY(!wizard->property("acceptEnabled").toBool());

        QSignalSpy saved(wizard, SIGNAL(ruleSaved(QVariant)));
        QVERIFY(saved.isValid());
        QVERIFY(QMetaObject::invokeMethod(host.shown(QStringLiteral("ruleDialogCard")), "accepted"));
        QCOMPARE(saved.count(), 0);
        QVERIFY(!wizard->property("acceptEnabled").toBool());
        QVERIFY(wizard->property("opened").toBool());
    }

    /// Accepting inside the 50 ms validation debounce window synchronously
    /// recomputes validationIssues and blocks saving an invalid rule.
    void addRuleWizard_rejectsInvalidRuleBeforeValidationDebounceFires()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));

        QVariantMap validRule{
            {QStringLiteral("id"), QStringLiteral("{22222222-2222-2222-2222-222222222222}")},
            {QStringLiteral("name"), QStringLiteral("Debounce Test")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("priority"), 16},
            {QStringLiteral("match"),
             QVariantMap{{QStringLiteral("field"), QStringLiteral("appId")},
                         {QStringLiteral("op"), QStringLiteral("equals")},
                         {QStringLiteral("value"), QStringLiteral("firefox")}}},
            {QStringLiteral("actions"), QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}}}};
        QVariantMap invalidRule = validRule;
        invalidRule[QStringLiteral("actions")] =
            QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("setEngineMode")},
                                     {QStringLiteral("mode"), QStringLiteral("snapping")}}};

        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QTRY_VERIFY(host.shown(QStringLiteral("ruleStart_floatApp")) != nullptr);
        host.click(host.shown(QStringLiteral("ruleStart_floatApp")));
        host.click(host.shown(QStringLiteral("accept")));
        QTRY_COMPARE(wizard->property("currentStep").toInt(), 1);
        QVERIFY(wizard->setProperty("_workingRule", validRule));
        QTRY_VERIFY(wizard->property("acceptEnabled").toBool());

        QVERIFY(wizard->setProperty("_workingRule", invalidRule));
        QVERIFY(wizard->property("acceptEnabled").toBool());

        QSignalSpy wizardSaved(wizard, SIGNAL(ruleSaved(QVariant)));
        QVERIFY(wizardSaved.isValid());
        QVERIFY(QMetaObject::invokeMethod(host.shown(QStringLiteral("ruleDialogCard")), "accepted"));
        QCOMPARE(wizardSaved.count(), 0);
        QVERIFY(!wizard->property("acceptEnabled").toBool());
        QVERIFY(wizard->property("opened").toBool());
    }

    /// Typing into matchStringValueField enables Add rule immediately without
    /// leaving focus or disrupting cursor position.
    void addRuleWizard_typingMatchValueEnablesAddRuleWithoutFocusLoss()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));

        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QTRY_VERIFY(host.shown(QStringLiteral("ruleStart_floatApp")) != nullptr);
        host.click(host.shown(QStringLiteral("ruleStart_floatApp")));
        host.click(host.shown(QStringLiteral("accept")));
        QTRY_COMPARE(wizard->property("currentStep").toInt(), 1);
        QVERIFY(!wizard->property("acceptEnabled").toBool());

        QQuickItem* valueField = nullptr;
        QTRY_VERIFY((valueField = host.shown(QStringLiteral("matchStringValueField"))) != nullptr);
        host.click(valueField);
        QTRY_VERIFY(valueField->hasActiveFocus());

        for (const char ch : std::string_view("firefox")) {
            QTest::keyClick(host.quickWindow(), ch);
        }
        QVERIFY(valueField->hasActiveFocus());
        QCOMPARE(valueField->property("text").toString(), QStringLiteral("firefox"));
        QCOMPARE(valueField->property("cursorPosition").toInt(), 7);
        QVERIFY(wizard->property("acceptEnabled").toBool());

        // Mid-string insertion preserves cursor position and focus.
        QTest::keyClick(host.quickWindow(), Qt::Key_Left);
        QTest::keyClick(host.quickWindow(), Qt::Key_Left);
        QTest::keyClick(host.quickWindow(), 'x');
        QVERIFY(valueField->hasActiveFocus());
        QCOMPARE(valueField->property("text").toString(), QStringLiteral("firefxox"));
        QCOMPARE(valueField->property("cursorPosition").toInt(), 6);
    }

    /// AddRuleWizard displays the priority the controller will assign (16 for
    /// the first rule, not the 200 band seed) and preserves an explicit
    /// user-edited priority on commit.
    void addRuleWizard_displayedPriorityMatchesAddedRule()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* rules = h.controller(QStringLiteral("rules"));
        QVERIFY(rules != nullptr);
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));

        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QTRY_VERIFY(host.shown(QStringLiteral("ruleStart_floatApp")) != nullptr);
        host.click(host.shown(QStringLiteral("ruleStart_floatApp")));
        host.click(host.shown(QStringLiteral("accept")));
        QTRY_COMPARE(wizard->property("currentStep").toInt(), 1);

        QQuickItem* prioritySpin = nullptr;
        QTRY_VERIFY((prioritySpin = host.shown(QStringLiteral("rulePrioritySpin"))) != nullptr);
        const int displayedDefault = prioritySpin->property("value").toInt();
        QCOMPARE(displayedDefault, 16);

        QQuickItem* valueField = host.shown(QStringLiteral("matchStringValueField"));
        QVERIFY(valueField != nullptr);
        host.click(valueField);
        QTRY_VERIFY(valueField->hasActiveFocus());
        for (const char ch : std::string_view("firefox")) {
            QTest::keyClick(host.quickWindow(), ch);
        }
        QVERIFY(wizard->property("acceptEnabled").toBool());

        host.click(host.shown(QStringLiteral("accept")));
        QTRY_VERIFY(!wizard->property("visible").toBool());

        QVariantList snapshot;
        QVERIFY(QMetaObject::invokeMethod(rules, "rulesSnapshot", Q_RETURN_ARG(QVariantList, snapshot)));
        QCOMPARE(snapshot.size(), 1);
        QCOMPARE(snapshot.first().toMap().value(QStringLiteral("priority")).toInt(), displayedDefault);

        // Second rule with an explicit user-edited priority keeps that priority.
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QTRY_VERIFY(host.shown(QStringLiteral("ruleStart_floatApp")) != nullptr);
        host.click(host.shown(QStringLiteral("ruleStart_floatApp")));
        host.click(host.shown(QStringLiteral("accept")));
        QTRY_COMPARE(wizard->property("currentStep").toInt(), 1);

        QTRY_VERIFY((prioritySpin = host.shown(QStringLiteral("rulePrioritySpin"))) != nullptr);
        QVERIFY(prioritySpin->setProperty("value", 42));
        QVERIFY(QMetaObject::invokeMethod(prioritySpin, "valueModified"));
        valueField = host.shown(QStringLiteral("matchStringValueField"));
        QVERIFY(valueField != nullptr);
        host.click(valueField);
        QTRY_VERIFY(valueField->hasActiveFocus());
        for (const char ch : std::string_view("kitty")) {
            QTest::keyClick(host.quickWindow(), ch);
        }
        QVERIFY(wizard->property("acceptEnabled").toBool());

        host.click(host.shown(QStringLiteral("accept")));
        QTRY_VERIFY(!wizard->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(rules, "rulesSnapshot", Q_RETURN_ARG(QVariantList, snapshot)));
        QCOMPARE(snapshot.size(), 2);
        bool foundCustom = false;
        for (const QVariant& entry : snapshot) {
            const QVariantMap map = entry.toMap();
            if (map.value(QStringLiteral("priority")).toInt() == 42) {
                foundCustom = true;
            }
        }
        QVERIFY(foundCustom);
    }

    /// An option of the filter menu changes and the menu stays open and in its
    /// place. The button closes the menu, also after a long press.
    void rulesPage_filterMenuStaysOpen()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        auto* rules = h.controller(QStringLiteral("rules"));
        QVERIFY(rules != nullptr);
        QString seedId;
        QVERIFY(QMetaObject::invokeMethod(rules, "addRuleFromJson", Q_RETURN_ARG(QString, seedId),
                                          Q_ARG(QVariantMap, ruleWithNestedConditionAndCurve())));
        QVERIFY(!seedId.isEmpty());
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));
        auto* page = qobject_cast<QQuickItem*>(host.page.get());
        auto* button = findVisualChild(page, QStringLiteral("rulesFilterButton"));
        QVERIFY(button != nullptr);
        QObject* menu = button->findChild<QObject*>(QStringLiteral("filterMenu"));
        QVERIFY(menu != nullptr);
        host.click(button);
        QTRY_VERIFY(menu->property("opened").toBool());
        host.settle();
        const auto menuLeft = [&] {
            auto* content = menu->property("contentItem").value<QQuickItem*>();
            return content->mapToScene(QPointF()).x();
        };
        const qreal left = menuLeft();
        const auto excluded = [&] {
            return button->property("excluded").value<QJSValue>().property(QStringLiteral("length")).toInt();
        };

        int expected = 0;
        for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Space}) {
            QTest::keyClick(host.quickWindow(), Qt::Key_Down);
            QTest::keyClick(host.quickWindow(), key);
            QCOMPARE(excluded(), ++expected);
            QTest::qWait(200);
            QVERIFY(menu->property("opened").toBool());
            host.settle();
            QCOMPARE(menuLeft(), left);
        }

        const QPoint center = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        QTest::mousePress(host.quickWindow(), Qt::LeftButton, Qt::NoModifier, center);
        QTest::qWait(300);
        QTest::mouseRelease(host.quickWindow(), Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTest::qWait(100);
        QVERIFY(!menu->property("visible").toBool());

        // The scroll bar has room beside the buttons.
        auto* add = findVisualChild(page, QStringLiteral("addRuleButton"));
        QVERIFY(add != nullptr);
        QVERIFY(add->mapToItem(page, QPointF(add->width(), 0)).x() <= page->width() - 12);
    }

    /// Ctrl+F goes to the search field and moves it into view.
    void rulesPage_findShortcutGoesToTheSearchField()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        auto* rules = h.controller(QStringLiteral("rules"));
        QVERIFY(rules != nullptr);
        for (int i = 0; i < 8; ++i) {
            QVariantMap rule = ruleWithNestedConditionAndCurve();
            rule[QStringLiteral("id")] = QStringLiteral("{11111111-1111-1111-1111-11111111111%1}").arg(i);
            QString id;
            QVERIFY(QMetaObject::invokeMethod(rules, "addRuleFromJson", Q_RETURN_ARG(QString, id),
                                              Q_ARG(QVariantMap, rule)));
            QVERIFY(!id.isEmpty());
        }
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        auto* page = qobject_cast<QQuickItem*>(host.page.get());
        host.quickWindow()->resize(520, 300);
        page->setSize(QSizeF(520, 300));
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));
        auto* field = findVisualChild(page, QStringLiteral("rulesSearchField"));
        QVERIFY(field != nullptr);
        host.settle();
        QTRY_VERIFY(page->property("contentHeight").toReal() > 600);
        page->setProperty("contentY", page->property("contentHeight").toReal() - page->height());
        QVERIFY(field->mapToItem(page, QPointF()).y() < 0);
        QTest::keyClick(host.quickWindow(), Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(field->hasActiveFocus());
        QTRY_VERIFY(field->mapToItem(page, QPointF()).y() >= 0);
    }

    /// The Tab key moves a control of a long rule into view.
    void addRuleWizard_scrollsToTheControlWithTheKeyboard()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QQmlEngine engine;
        const RulesPageHost host = createRulesPageHost(h, engine);
        QVERIFY(host.page != nullptr && host.window != nullptr);
        host.quickWindow()->resize(520, 420);
        QVERIFY(QTest::qWaitForWindowActive(host.quickWindow()));
        QObject* wizard = host.page->findChild<QObject*>(QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QVERIFY(QMetaObject::invokeMethod(wizard, "open"));
        QTRY_VERIFY(wizard->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(wizard, "_onChosen",
                                          Q_ARG(QVariant, QVariant(ruleWithNestedConditionAndCurve()))));
        QQuickItem* flick = host.shown(QStringLiteral("ruleDialogFlickable"));
        QQuickItem* add = host.shown(QStringLiteral("addActionButton"));
        QVERIFY(flick != nullptr && add != nullptr);
        const auto isInView = [flick, add] {
            const qreal top = add->mapToItem(flick, QPointF()).y();
            return top >= 0 && top + add->height() <= flick->height();
        };
        host.settle();
        QVERIFY(flick->height() > 0);
        QVERIFY(!isInView());
        add->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(isInView());
    }

    void qmlSources_portedFilesArePure()
    {
        const QStringList portedFiles{
            QStringLiteral("qml/components/MatchValueCombo.qml"),
            QStringLiteral("qml/dialogs/WindowPickerDialog.qml"),
            QStringLiteral("qml/pages/rules/MatchLeafEditor.qml"),
            QStringLiteral("qml/pages/rules/MatchExpressionView.qml"),
            QStringLiteral("qml/pages/rules/MatchExpressionEditor.qml"),
            QStringLiteral("qml/pages/rules/ActionPresetEditor.qml"),
            QStringLiteral("qml/pages/rules/ActionShaderParamsEditor.qml"),
            QStringLiteral("qml/pages/rules/ActionParamPickers.qml"),
            QStringLiteral("qml/pages/rules/ActionParamEditors.qml"),
            QStringLiteral("qml/pages/rules/ActionRow.qml"),
            QStringLiteral("qml/pages/rules/ActionListView.qml"),
            QStringLiteral("qml/pages/rules/ActionListEditor.qml"),
            QStringLiteral("qml/dialogs/QuestionDialog.qml"),
            QStringLiteral("qml/pages/rules/AddRuleWizard.qml"),
            QStringLiteral("qml/pages/rules/RuleDetailPane.qml"),
            QStringLiteral("qml/pages/rules/RuleEditorBody.qml"),
            QStringLiteral("qml/pages/rules/RuleEditorStatusBar.qml"),
            QStringLiteral("qml/pages/rules/RuleListPane.qml"),
            QStringLiteral("qml/pages/rules/RuleStartPicker.qml"),
            QStringLiteral("qml/pages/rules/RuleStartTile.qml"),
            QStringLiteral("qml/pages/rules/RuleVocabularyButton.qml"),
            QStringLiteral("qml/pages/rules/RuleVocabularyPicker.qml"),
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
            QVERIFY2(!src.contains(QLatin1String("ThemeFallbackColorControl")), qPrintable(rel));
            const QString stripped = PlacementTest::stripComments(src);
            const auto match = unannotatedTypedFnRe.match(stripped);
            QVERIFY2(!match.hasMatch(), qPrintable(rel + QStringLiteral(": ") + match.captured(0)));
        }
    }

    void matchValueCombo_caseInsensitiveLookupPlaceholderAndRawFallback()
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

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                width: 480
                height: 240
                visible: true
                color: Theme.surface

                property var pickedValues: []
                property alias combo: combo

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                MatchValueCombo {
                    id: combo
                    x: Metrics.space16
                    y: Metrics.space16
                    width: 240
                    model: [
                        { "label": "Primary DP-1", "value": "DP-1" },
                        { "label": "Secondary HDMI-2", "value": "HDMI-2" }
                    ]
                    textRole: "label"
                    valueRole: "value"
                    placeholderText: "Choose a monitor…"
                    value: ""
                    onPicked: val => {
                        win.pickedValues = win.pickedValues.concat([val]);
                        combo.value = val;
                    }
                }
            }
        )");

        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/MatchValueComboHost.qml"));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* combo = winObj->property("combo").value<QQuickItem*>();
        QVERIFY(combo != nullptr);
        QCOMPARE(combo->property("currentIndex").toInt(), -1);
        QCOMPARE(combo->property("displayText").toString(), QStringLiteral("Choose a monitor…"));

        // Case-insensitive match selects DP-1.
        combo->setProperty("value", QStringLiteral("dp-1"));
        QTRY_COMPARE(combo->property("currentIndex").toInt(), 0);
        QCOMPARE(combo->property("displayText").toString(), QStringLiteral("Primary DP-1"));

        // Unknown wire value displays raw rather than blank.
        combo->setProperty("value", QStringLiteral("DP-99"));
        QTRY_COMPARE(combo->property("currentIndex").toInt(), -1);
        QCOMPARE(combo->property("displayText").toString(), QStringLiteral("DP-99"));

        // Activating index 1 emits picked("HDMI-2"); re-activating index 1 emits nothing.
        QVERIFY(QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, 1)));
        QCOMPARE(winObj->property("pickedValues").toList().size(), 1);
        QCOMPARE(winObj->property("pickedValues").toList().first().toString(), QStringLiteral("HDMI-2"));
        QVERIFY(QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, 1)));
        QCOMPARE(winObj->property("pickedValues").toList().size(), 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void windowPickerDialog_filterSelectionEmptyTimeoutClampAndFocusRestore()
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

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                width: 640
                height: 520
                visible: true
                color: Theme.surface

                property string lastPicked: ""
                property int pageFinds: 0
                property alias triggerButton: triggerBtn
                property alias picker: pickerDialog
                property alias windowsPart: fakeWindows

                Shortcut {
                    sequences: [StandardKey.Find]
                    onActivated: win.pageFinds++
                }

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                QtObject {
                    id: fakeWindows
                    property var snapshot: [
                        { "appName": "firefox", "windowClass": "org.mozilla.firefox", "rawWindowClass": "navigator firefox", "desktopFile": "org.mozilla.firefox.desktop", "caption": "Phosphor Docs" },
                        { "appName": "kitty", "windowClass": "kitty", "rawWindowClass": "kitty kitty", "desktopFile": "", "caption": "Terminal — zsh" },
                        { "appName": "", "windowClass": "", "rawWindowClass": "", "desktopFile": "", "caption": "Untagged Dialog" }
                    ]
                    signal available(var windows)
                    signal timedOut()
                    function cached() { return snapshot; }
                    function request() {}
                }

                PushButton {
                    id: triggerBtn
                    x: Metrics.space16
                    y: Metrics.space16
                    text: "Pick Window"
                    onClicked: {
                        pickerDialog.focusReturnItem = triggerBtn;
                        pickerDialog.openForApps();
                    }
                }

                WindowPickerDialog {
                    id: pickerDialog
                    runningWindows: fakeWindows
                    onPicked: val => win.lastPicked = val
                }
            }
        )");

        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/WindowPickerHost.qml"));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* triggerBtn = winObj->property("triggerButton").value<QQuickItem*>();
        QObject* picker = winObj->property("picker").value<QObject*>();
        QObject* windowsPart = winObj->property("windowsPart").value<QObject*>();
        QVERIFY(triggerBtn != nullptr);
        QVERIFY(picker != nullptr);
        QVERIFY(windowsPart != nullptr);

        // Focus trigger, open modal for apps.
        triggerBtn->forceActiveFocus();
        QTRY_VERIFY(triggerBtn->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(triggerBtn, "clicked"));
        QTRY_COMPARE(picker->property("opened").toBool(), true);

        // Verify strict clamping inside window - 2 * margins.
        QVERIFY(picker->property("width").toReal() <= 640.0 - 16.0);
        QVERIFY(picker->property("height").toReal() <= 520.0 - 16.0);

        auto* card = qobject_cast<QQuickItem*>(picker->property("contentItem").value<QObject*>());
        QVERIFY(card != nullptr);
        QQuickItem* searchField = findVisualChild(card, QStringLiteral("windowPickerSearchField"));
        QQuickItem* listView = findVisualChild(card, QStringLiteral("windowPickerListView"));
        QQuickItem* errorBanner = findVisualChild(card, QStringLiteral("windowPickerErrorBanner"));
        QVERIFY(searchField != nullptr);
        QVERIFY(listView != nullptr);
        QVERIFY(errorBanner != nullptr);
        QTRY_VERIFY(searchField->hasActiveFocus());
        QCOMPARE(listView->property("count").toInt(), 3);
        QCOMPARE(errorBanner->isVisible(), false);

        // Filter narrows to kitty.
        searchField->setProperty("text", QStringLiteral("Terminal"));
        QTRY_COMPARE(listView->property("count").toInt(), 1);

        // Ctrl+F goes to the filter field and selects its text, also when the
        // page below the dialog has a search field of its own.
        listView->forceActiveFocus();
        QVERIFY(!searchField->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(searchField->hasActiveFocus());
        QCOMPARE(searchField->property("selectedText").toString(), QStringLiteral("Terminal"));
        QCOMPARE(winObj->property("pageFinds").toInt(), 0);

        // Return picks kitty and restores focus to triggerBtn.
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(picker->property("opened").toBool(), false);
        QCOMPARE(winObj->property("lastPicked").toString(), QStringLiteral("kitty"));
        QTRY_VERIFY(triggerBtn->hasActiveFocus());

        // Open for desktopFiles -> kitty has no desktop file so row 1 is disabled; Escape closes and restores focus.
        QVERIFY(QMetaObject::invokeMethod(picker, "openForDesktopFiles"));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QQuickItem* row1 = nullptr;
        QTRY_VERIFY((row1 = findVisualChild(card, QStringLiteral("windowPickerRow_1"))) != nullptr);
        QCOMPARE(row1->isEnabled(), false);

        // Timeout clears list and shows pinned error banner outside ListView.
        QVERIFY(QMetaObject::invokeMethod(windowsPart, "timedOut"));
        QTRY_COMPARE(errorBanner->isVisible(), true);
        QCOMPARE(listView->property("count").toInt(), 0);
        QVERIFY(errorBanner->parentItem() != listView);

        // Escape dismisses modal and restores focus.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(picker->property("opened").toBool(), false);
        QTRY_VERIFY(triggerBtn->hasActiveFocus());

        // Strict clamping on tiny host (no overflow).
        window->resize(260, 220);
        QTRY_COMPARE(window->width(), 260);
        QVERIFY(QMetaObject::invokeMethod(picker, "openForTitles"));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTRY_VERIFY(picker->property("width").toReal() <= 260.0 - 16.0);
        QTRY_VERIFY(picker->property("height").toReal() <= 220.0 - 16.0);
        QTRY_VERIFY(card->implicitHeight() <= picker->property("height").toReal());
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_COMPARE(picker->property("opened").toBool(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void windowPickerDialog_keyboardNavRepeatFallbackRefreshAndNarrowCard()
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

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                width: 640
                height: 520
                visible: true
                color: Theme.surface

                property string lastPicked: ""
                property int pickedCount: 0
                property alias hiddenTrigger: hiddenBtn
                property alias fallbackBtn: fallbackBtn
                property alias picker: pickerDialog
                property alias windowsPart: fakeWindows

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                QtObject {
                    id: fakeWindows
                    property var snapshot: [
                        { "appName": "", "windowClass": "", "rawWindowClass": "", "desktopFile": "", "caption": "Classless First" },
                        { "appName": "firefox", "windowClass": "org.mozilla.firefox", "rawWindowClass": "navigator firefox", "desktopFile": "org.mozilla.firefox.desktop", "caption": "Phosphor Docs" },
                        { "appName": "", "windowClass": "", "rawWindowClass": "", "desktopFile": "", "caption": "Classless Middle" },
                        { "appName": "kitty", "windowClass": "kitty", "rawWindowClass": "kitty kitty", "desktopFile": "kitty.desktop", "caption": "Terminal" },
                        { "appName": "", "windowClass": "", "rawWindowClass": "", "desktopFile": "", "caption": "Classless Last" }
                    ]
                    signal available(var windows)
                    signal timedOut()
                    function cached() { return snapshot; }
                    function request() {}
                }

                PushButton {
                    id: hiddenBtn
                    x: Metrics.space16
                    y: Metrics.space16
                    visible: false
                    text: "Hidden Trigger"
                }

                PushButton {
                    id: fallbackBtn
                    x: Metrics.space16
                    y: Metrics.space48
                    text: "Fallback Target"
                }

                WindowPickerDialog {
                    id: pickerDialog
                    runningWindows: fakeWindows
                    fallbackFocusItem: fallbackBtn
                    onPicked: val => {
                        win.lastPicked = val;
                        win.pickedCount += 1;
                    }
                }
            }
        )");

        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/WindowPickerNavHost.qml"));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* hiddenTrigger = winObj->property("hiddenTrigger").value<QQuickItem*>();
        auto* fallbackBtn = winObj->property("fallbackBtn").value<QQuickItem*>();
        QObject* picker = winObj->property("picker").value<QObject*>();
        QObject* windowsPart = winObj->property("windowsPart").value<QObject*>();
        QVERIFY(hiddenTrigger != nullptr);
        QVERIFY(fallbackBtn != nullptr);
        QVERIFY(picker != nullptr);
        QVERIFY(windowsPart != nullptr);

        QVERIFY(QMetaObject::invokeMethod(picker, "openForApps"));
        QTRY_COMPARE(picker->property("opened").toBool(), true);

        auto* card = qobject_cast<QQuickItem*>(picker->property("contentItem").value<QObject*>());
        QVERIFY(card != nullptr);
        QQuickItem* searchField = findVisualChild(card, QStringLiteral("windowPickerSearchField"));
        QQuickItem* listView = findVisualChild(card, QStringLiteral("windowPickerListView"));
        QVERIFY(searchField != nullptr);
        QVERIFY(listView != nullptr);
        QTRY_VERIFY(searchField->hasActiveFocus());
        QCOMPARE(listView->property("count").toInt(), 5);
        QCOMPARE(listView->property("currentIndex").toInt(), -1);

        // Same-length model refresh must not snap currentIndex to disabled row 0.
        QVariantList refreshed = windowsPart->property("snapshot").toList();
        QCOMPARE(refreshed.size(), 5);
        QVERIFY(QMetaObject::invokeMethod(windowsPart, "available", Q_ARG(QVariant, QVariant::fromValue(refreshed))));
        QCoreApplication::processEvents();
        QCOMPARE(listView->property("currentIndex").toInt(), -1);

        // Down from searchField skips disabled row 0 -> lands on row 1 (firefox).
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(listView->hasActiveFocus());
        QCOMPARE(listView->property("currentIndex").toInt(), 1);

        // Down skips disabled row 2 -> lands on row 3 (kitty).
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(listView->property("currentIndex").toInt(), 3);

        // Auto-repeated Home is suppressed; non-repeat Home skips disabled row 0 -> row 1.
        QKeyEvent repeatHome(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier, QString(), true);
        QCoreApplication::sendEvent(window, &repeatHome);
        QCOMPARE(listView->property("currentIndex").toInt(), 3);
        QTest::keyClick(window, Qt::Key_Home);
        QCOMPARE(listView->property("currentIndex").toInt(), 1);

        // Auto-repeated End is suppressed; non-repeat End skips disabled row 4 -> row 3.
        QKeyEvent repeatEnd(QEvent::KeyPress, Qt::Key_End, Qt::NoModifier, QString(), true);
        QCoreApplication::sendEvent(window, &repeatEnd);
        QCOMPARE(listView->property("currentIndex").toInt(), 1);
        QTest::keyClick(window, Qt::Key_End);
        QCOMPARE(listView->property("currentIndex").toInt(), 3);

        // Up skips disabled row 2 -> row 1; next Up returns focus to searchField with currentIndex -1.
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(listView->property("currentIndex").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(listView->property("currentIndex").toInt(), -1);
        QTRY_VERIFY(searchField->hasActiveFocus());

        // Auto-repeated Return does not pick; real Return picks firefox once.
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(listView->property("currentIndex").toInt(), 1);
        QKeyEvent repeatReturn(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QString(), true);
        QCoreApplication::sendEvent(window, &repeatReturn);
        QCOMPARE(winObj->property("pickedCount").toInt(), 0);
        QCOMPARE(picker->property("opened").toBool(), true);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(picker->property("opened").toBool(), false);
        QCOMPARE(winObj->property("pickedCount").toInt(), 1);
        QCOMPARE(winObj->property("lastPicked").toString(), QStringLiteral("firefox"));

        // Hidden focusReturnItem falls back to fallbackFocusItem on close.
        picker->setProperty("focusReturnItem", QVariant::fromValue(hiddenTrigger));
        QVERIFY(QMetaObject::invokeMethod(picker, "openForApps"));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(picker->property("opened").toBool(), false);
        QTRY_VERIFY(fallbackBtn->hasActiveFocus());

        // Narrow/short host 260x220 keeps dialogCard.implicitHeight <= dialog.height.
        window->resize(260, 220);
        QTRY_COMPARE(window->width(), 260);
        QTRY_COMPARE(window->height(), 220);
        QVERIFY(QMetaObject::invokeMethod(picker, "openForTitles"));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTRY_VERIFY(picker->property("width").toReal() <= 260.0 - 16.0);
        QTRY_VERIFY(picker->property("height").toReal() <= 220.0 - 16.0);
        QTRY_VERIFY(card->implicitHeight() <= picker->property("height").toReal());
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_COMPARE(picker->property("opened").toBool(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void matchExpressionAndLeafEditor_promoteKindSwitchFieldsAndSpinBoxSync()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property var matchNode: ({ "field": "appId", "op": "equals", "value": "firefox" })
                property alias matchEditor: editor
                property alias picker: pickerDialog

                width: 920
                height: 640
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                QtObject {
                    id: fakeWindows
                    signal available(var windows)
                    signal timedOut()
                    function cached() {
                        return [{ "appName": "code", "windowClass": "code", "rawWindowClass": "code Code", "desktopFile": "code.desktop", "caption": "Editor" }];
                    }
                    function request() {}
                }

                WindowPickerDialog {
                    id: pickerDialog
                    runningWindows: fakeWindows
                }

                QtObject {
                    id: fakeSettings
                    property var screens: [
                        { "name": "DP-1", "displayLabel": "Dell U2723QE · DP-1", "isPrimary": true, "width": 3840, "height": 2160 },
                        { "name": "HDMI-1", "displayLabel": "LG 27GL850 · HDMI-1", "isPrimary": false, "width": 2560, "height": 1440 }
                    ]
                    property var activities: [{ "id": "act-1", "name": "Work" }]
                    property int virtualDesktopCount: 3
                    property var virtualDesktopNames: ["Main", "Code", "Comms"]
                    property var activeLayoutMatchOptions: [
                        { "id": "{11111111-1111-1111-1111-111111111111}", "displayName": "3 Columns" }
                    ]
                    property var windowPicker: pickerDialog
                }

                MatchExpressionEditor {
                    id: editor
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    node: win.matchNode
                    controller: win.ruleController
                    appSettings: fakeSettings
                    matchFieldOptions: win.ruleController.matchFields()
                    widestOperatorTextWidth: 110
                    removable: false
                    onNodeEdited: updated => win.matchNode = updated
                }
            }
        )");

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/MatchEditorHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* editor = winObj->property("matchEditor").value<QQuickItem*>();
        QVERIFY(editor != nullptr);

        // Leaf root: window picker button opens picker and writes value back.
        QQuickItem* pickBtn = nullptr;
        QTRY_VERIFY((pickBtn = findVisualChild(editor, QStringLiteral("pickWindowButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(pickBtn, "clicked"));
        QObject* picker = winObj->property("picker").value<QObject*>();
        QVERIFY(picker != nullptr);
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(picker, "picked", Q_ARG(QString, QStringLiteral("code"))));
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_COMPARE(winObj->property("matchNode").toMap().value(QStringLiteral("value")).toString(),
                     QStringLiteral("code"));

        // Promote bare leaf root to `all` group via promoteAddConditionButton + grouped picker.
        QQuickItem* promoteBtn = nullptr;
        QTRY_VERIFY((promoteBtn = findVisualChild(editor, QStringLiteral("promoteAddConditionButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(promoteBtn, "clicked"));
        QObject* addCondPicker = editor->findChild<QObject*>(QStringLiteral("addConditionPicker"));
        QVERIFY(addCondPicker != nullptr);
        QTRY_COMPARE(addCondPicker->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(addCondPicker, "picked", Q_ARG(QString, QStringLiteral("title"))));
        QVERIFY(QMetaObject::invokeMethod(addCondPicker, "close"));
        QTRY_VERIFY(winObj->property("matchNode").toMap().contains(QStringLiteral("all")));
        QCOMPARE(winObj->property("matchNode").toMap().value(QStringLiteral("all")).toList().size(), 2);

        // Switch group kind from ALL to ANY via Segmented control.
        QQuickItem* kindSeg = nullptr;
        QTRY_VERIFY((kindSeg = findVisualChild(editor, QStringLiteral("matchGroupKindSegmented"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(kindSeg, "picked", Q_ARG(QVariant, QVariant(QStringLiteral("any")))));
        QTRY_VERIFY(winObj->property("matchNode").toMap().contains(QStringLiteral("any")));

        // Seed a numeric leaf (screenWidth) and test focused SpinBox external reset sync.
        QVariantMap numLeaf;
        numLeaf.insert(QStringLiteral("field"), QStringLiteral("screenWidth"));
        numLeaf.insert(QStringLiteral("op"), QStringLiteral("greaterThan"));
        numLeaf.insert(QStringLiteral("value"), 1920);
        winObj->setProperty("matchNode", numLeaf);

        QQuickItem* numSpin = nullptr;
        QTRY_VERIFY((numSpin = findVisualChild(editor, QStringLiteral("matchNumberValueSpin"))) != nullptr);
        QTRY_COMPARE(numSpin->property("value").toInt(), 1920);

        numSpin->forceActiveFocus();
        QTRY_VERIFY(numSpin->hasActiveFocus());
        auto* spinInput = qobject_cast<QQuickItem*>(numSpin->property("contentItem").value<QObject*>());
        QVERIFY(spinInput != nullptr);
        spinInput->setProperty("text", QStringLiteral("9999"));

        // External node update while focused clears focus and syncs value + editor text.
        QVariantMap resetLeaf = numLeaf;
        resetLeaf.insert(QStringLiteral("value"), 2560);
        winObj->setProperty("matchNode", resetLeaf);
        QTRY_VERIFY(!numSpin->hasActiveFocus());
        QTRY_COMPARE(numSpin->property("value").toInt(), 2560);
        QTRY_COMPARE(spinInput->property("text").toString(), numSpin->property("displayText").toString());

        // Bool leaf toggle updates value.
        QVariantMap boolLeaf;
        boolLeaf.insert(QStringLiteral("field"), QStringLiteral("isFullscreen"));
        boolLeaf.insert(QStringLiteral("op"), QStringLiteral("equals"));
        boolLeaf.insert(QStringLiteral("value"), false);
        winObj->setProperty("matchNode", boolLeaf);
        QQuickItem* boolSwitch = nullptr;
        QTRY_VERIFY((boolSwitch = findVisualChild(editor, QStringLiteral("matchBoolValueSwitch"))) != nullptr);
        boolSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(boolSwitch, "toggled"));
        QCOMPARE(winObj->property("matchNode").toMap().value(QStringLiteral("value")).toBool(), true);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void actionListEditorRowParamsPresetAndShaderParams()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property bool matchIsContextOnly: false
                property var actionsList: [
                    { "type": "setOpacity", "value": 0.85 },
                    { "type": "setBorderColorActive", "value": "#FF3B82F6" },
                    { "type": "routeToScreen", "targetScreenId": "DP-1" },
                    { "type": "overrideAnimationShader", "event": "window.appearance.open", "effectId": "pack.glow", "presetId": "preset.vivid", "params": { "intensity": 0.8 } }
                ]
                property alias actionListEditor: listEditor
                property alias fakePresetBridge: animPresets

                width: 960
                height: 760
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                QtObject {
                    id: animPresets
                    property var rows: [
                        { "id": "preset.vivid", "name": "Vivid Glow" },
                        { "id": "preset.soft", "name": "Soft Glow" }
                    ]
                    signal presetsChanged(string packId)
                    function presetsFor(packId) { return packId === "pack.glow" ? rows : []; }
                    function effectiveParams(packId, presetId, deltas) {
                        const base = presetId === "preset.vivid" ? { "intensity": 0.6, "radius": 12 } : { "intensity": 0.3, "radius": 6 };
                        return Object.assign({}, base, deltas || {});
                    }
                }

                QtObject {
                    id: fakeAnimCtrl
                    property var stockSuppressedEvents: []
                    function eventSections() {
                        return [{
                            "label": "Window",
                            "paths": [
                                { "path": "window.appearance.open", "label": "Window opened", "isCategory": false, "acceptsWindowRules": true }
                            ]
                        }];
                    }
                    function availableShaderEffects() {
                        return [{ "id": "pack.glow", "name": "Phosphor Glow", "category": "Light" }];
                    }
                    function availableShaderEffectsForPath(path) {
                        return availableShaderEffects();
                    }
                    function shaderParameters(effectId) {
                        if (effectId !== "pack.glow")
                            return [];
                        return [
                            { "id": "intensity", "name": "Intensity", "type": "float", "default": 0.5, "min": 0.0, "max": 1.0, "step": 0.05 },
                            { "id": "radius", "name": "Radius", "type": "int", "default": 8, "min": 1, "max": 32, "step": 1 }
                        ];
                    }
                    function isValidEventPath(p) { return p === "window.appearance.open"; }
                    function eventPathAcceptsWindowRules(p) { return true; }
                    function supportsShaderLeg(p) { return true; }
                    function eventLabel(p) { return "Window opened"; }
                }

                QtObject {
                    id: fakeSettings
                    property var layouts: [
                        { "id": "{11111111-1111-1111-1111-111111111111}", "displayName": "3 Columns", "category": 0, "zoneCount": 3, "zones": [] },
                        { "id": "tpl-1", "displayName": "Wide Strip", "isScrollingTemplate": true }
                    ]
                    property var screens: [
                        { "name": "DP-1", "displayLabel": "Dell U2723QE · DP-1", "isPrimary": true },
                        { "name": "HDMI-1", "displayLabel": "LG 27GL850 · HDMI-1", "isPrimary": false }
                    ]
                    property int virtualDesktopCount: 2
                    property var virtualDesktopNames: ["Main", "Work"]
                    property bool workspacesAvailable: true
                    property bool workspacesEnabled: true
                    property bool workspacesActive: true
                    property var namedWorkspaces: [{ "id": "{aaaa}", "name": "Dev" }]
                    property var namedEntryFields: ({ "id": "id", "name": "name" })
                    property var animationPresets: animPresets
                    property var overlayPresets: animPresets
                    property var surfacePresets: animPresets
                    property var animationsController: fakeAnimCtrl
                    property var overlaysPage: null
                    property var decorationPage: null
                    property var algorithmTuning: null
                    property var colorPicker: null
                    property var curvePicker: null
                    property int animationDuration: 220
                    property string defaultLayoutId: ""
                    property string defaultAutotileAlgorithm: ""
                    property bool autoAssignAllLayouts: false
                    property color highlightColor: Theme.accent
                    property color inactiveColor: Theme.muted
                }

                ActionListEditor {
                    id: listEditor
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    actions: win.actionsList
                    controller: win.ruleController
                    actionTypeOptions: win.ruleController.actionTypes()
                    appSettings: fakeSettings
                    matchIsContextOnly: win.matchIsContextOnly
                    onActionsEdited: updated => win.actionsList = updated
                }
            }
        )");

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/ActionListEditorHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* editor = winObj->property("actionListEditor").value<QQuickItem*>();
        QVERIFY(editor != nullptr);

        // Percent SpinBox renders 85% and syncs on external reset while focused.
        QQuickItem* numSpin = nullptr;
        QTRY_VERIFY((numSpin = findVisualChild(editor, QStringLiteral("actionNumberParamSpin"))) != nullptr);
        QTRY_COMPARE(numSpin->property("value").toInt(), 85);
        numSpin->forceActiveFocus();
        QTRY_VERIFY(numSpin->hasActiveFocus());
        auto* spinInput = qobject_cast<QQuickItem*>(numSpin->property("contentItem").value<QObject*>());
        QVERIFY(spinInput != nullptr);
        spinInput->setProperty("text", QStringLiteral("999"));

        QVariantList updated = winObj->property("actionsList").toList();
        QCOMPARE(updated.size(), 4);
        QVariantMap opacityAction = updated[0].toMap();
        opacityAction.insert(QStringLiteral("value"), 0.5);
        updated[0] = opacityAction;
        winObj->setProperty("actionsList", updated);
        QTRY_VERIFY(!numSpin->hasActiveFocus());
        QTRY_COMPARE(numSpin->property("value").toInt(), 50);
        QTRY_COMPARE(spinInput->property("text").toString(), numSpin->property("displayText").toString());

        // Color reset writes "accent" sentinel and updates hex label to "Accent".
        QQuickItem* colorResetBtn = nullptr;
        QQuickItem* colorHexLabel = nullptr;
        QTRY_VERIFY((colorResetBtn = findVisualChild(editor, QStringLiteral("actionColorResetButton"))) != nullptr);
        QTRY_VERIFY((colorHexLabel = findVisualChild(editor, QStringLiteral("actionColorHexLabel"))) != nullptr);
        QCOMPARE(colorHexLabel->property("text").toString(), QStringLiteral("#FF3B82F6"));
        QVERIFY(QMetaObject::invokeMethod(colorResetBtn, "clicked"));
        QTRY_VERIFY(winObj->property("actionsList").toList().size() > 1
                    && winObj->property("actionsList").toList()[1].toMap().value(QStringLiteral("value")).toString()
                        == QStringLiteral("accent"));
        QTRY_COMPARE(colorHexLabel->property("text").toString(), QStringLiteral("Accent"));

        // ActionPresetEditor lists presets + selects Soft Glow (index 2).
        QQuickItem* presetCombo = nullptr;
        QTRY_VERIFY((presetCombo = findVisualChild(editor, QStringLiteral("actionPresetCombo"))) != nullptr);
        QTRY_COMPARE(presetCombo->property("displayText").toString(), QStringLiteral("Vivid Glow"));
        QVERIFY(QMetaObject::invokeMethod(presetCombo, "activated", Q_ARG(int, 2)));
        QTRY_VERIFY(winObj->property("actionsList").toList().size() > 3
                    && winObj->property("actionsList").toList()[3].toMap().value(QStringLiteral("presetId")).toString()
                        == QStringLiteral("preset.soft"));

        // ActionShaderParamsEditor merged effectiveValues (intensity delta 0.8 + preset.soft radius 6).
        QQuickItem* shaderParams = nullptr;
        QTRY_VERIFY((shaderParams = findVisualChild(editor, QStringLiteral("actionShaderParamsEditor"))) != nullptr);
        QTRY_COMPARE(shaderParams->property("currentValues").toMap().value(QStringLiteral("radius")).toInt(), 6);
        QCOMPARE(shaderParams->property("currentValues").toMap().value(QStringLiteral("intensity")).toDouble(), 0.8);

        // Reset with preset engaged clears deltas to {} instead of pinning pack defaults.
        QQuickItem* resetParamsBtn = findVisualChild(shaderParams, QStringLiteral("resetParamsButton"));
        QVERIFY(resetParamsBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(resetParamsBtn, "clicked"));
        QTRY_VERIFY(
            winObj->property("actionsList").toList().size() > 3
            && winObj->property("actionsList").toList()[3].toMap().value(QStringLiteral("params")).toMap().isEmpty());

        // Append a new action row via Add action button + grouped picker.
        QQuickItem* addBtn = findVisualChild(editor, QStringLiteral("addActionButton"));
        QVERIFY(addBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(addBtn, "clicked"));
        QObject* addActPicker = editor->findChild<QObject*>(QStringLiteral("addActionPicker"));
        QVERIFY(addActPicker != nullptr);
        QTRY_COMPARE(addActPicker->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(addActPicker, "picked", Q_ARG(QString, QStringLiteral("float"))));
        QVERIFY(QMetaObject::invokeMethod(addActPicker, "close"));
        QTRY_COMPARE(winObj->property("actionsList").toList().size(), 5);

        // Remove the first row (while focused on SpinBox -> clears focus cleanly).
        QList<QQuickItem*> removeBtns = findAllVisualChildren(editor, QStringLiteral("removeActionButton"));
        QCOMPARE(removeBtns.size(), 5);
        QVERIFY(QMetaObject::invokeMethod(removeBtns.first(), "clicked"));
        QTRY_COMPARE(winObj->property("actionsList").toList().size(), 4);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void actionParamEditors_colorPickersAndVariantListZoneInputs()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Layouts
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property var minimalColorAction: ({ "type": "setBorderColorActive", "value": "accent" })
                property var externalColorAction: ({ "type": "setBorderColorActive", "value": "#FF3B82F6" })
                property var snapZoneAction: ({ "type": "snapToZone" })

                property alias minimalColorRow: minimalColorRow
                property alias externalColorRow: externalColorRow
                property alias externalPicker: fakeColorPicker
                property alias snapZoneRow: snapZoneRow

                width: 960
                height: 640
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                // Deliberately omits colorPicker, highlightColor, and inactiveColor.
                QtObject {
                    id: minimalSettings
                }

                QtObject {
                    id: fakeColorPicker
                    property bool visible: false
                    property color selectedColor: "#FF000000"
                    property int openCount: 0
                    signal accepted()
                    signal rejected()
                    function open() {
                        openCount += 1;
                        visible = true;
                    }
                }

                QtObject {
                    id: externalSettings
                    property var colorPicker: fakeColorPicker
                    property color highlightColor: Theme.accent
                    property color inactiveColor: Theme.muted
                }

                QtObject {
                    id: fakeZoneController
                    property var zoneNames: ["Editor", "Terminal", "Sidebar", "Docs"]
                    function formatZoneNameList(names) {
                        return Array.from(names || []).join(", ");
                    }
                    function parseZoneNameList(text) {
                        return String(text || "").split(",").map(s => s.trim()).filter(s => s.length > 0);
                    }
                    function defaultPayloadFor(typeWire) {
                        return win.ruleController.defaultPayloadFor(typeWire);
                    }
                }

                ColumnLayout {
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    spacing: Metrics.space12

                    ActionRow {
                        id: minimalColorRow
                        Layout.fillWidth: true
                        action: win.minimalColorAction
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: minimalSettings
                        matchIsContextOnly: false
                        onActionEdited: updated => win.minimalColorAction = updated
                    }

                    ActionRow {
                        id: externalColorRow
                        Layout.fillWidth: true
                        action: win.externalColorAction
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: externalSettings
                        matchIsContextOnly: false
                        onActionEdited: updated => win.externalColorAction = updated
                    }

                    ActionRow {
                        id: snapZoneRow
                        Layout.fillWidth: true
                        action: win.snapZoneAction
                        controller: fakeZoneController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: minimalSettings
                        matchIsContextOnly: false
                        onActionEdited: updated => win.snapZoneAction = updated
                    }
                }
            }
        )");

        QVariantMap snapAction;
        snapAction.insert(QStringLiteral("type"), QStringLiteral("snapToZone"));
        snapAction.insert(QStringLiteral("zones"), QVariantList{1, 2});
        snapAction.insert(QStringLiteral("zoneNames"),
                          QVariantList{QStringLiteral("Editor"), QStringLiteral("Terminal")});

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("snapZoneAction"), snapAction);
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/ActionParamEditorsHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* minimalColorRow = winObj->property("minimalColorRow").value<QQuickItem*>();
        auto* externalColorRow = winObj->property("externalColorRow").value<QQuickItem*>();
        QObject* externalPicker = winObj->property("externalPicker").value<QObject*>();
        auto* snapZoneRow = winObj->property("snapZoneRow").value<QQuickItem*>();
        QVERIFY(minimalColorRow != nullptr);
        QVERIFY(externalColorRow != nullptr);
        QVERIFY(externalPicker != nullptr);
        QVERIFY(snapZoneRow != nullptr);

        // RulesPage uses Phosphor.Design's in-window ColorButton picker with no
        // native QtQuick.Dialogs ColorDialog.
        const QString rulesPageSrc = PlacementTest::readModuleFile(QStringLiteral("qml/pages/rules/RulesPage.qml"));
        QVERIFY(!rulesPageSrc.contains(QStringLiteral("ColorDialog")));
        QVERIFY(!rulesPageSrc.contains(QStringLiteral("QtQuick.Dialogs")));

        // 1. Minimal settings -> built-in ColorButton picker is enabled and emits edits.
        QQuickItem* minimalSwatch = nullptr;
        QTRY_VERIFY((minimalSwatch = findVisualChild(minimalColorRow, QStringLiteral("actionColorSwatchButton")))
                    != nullptr);
        QCOMPARE(minimalSwatch->property("picker").toBool(), true);
        minimalSwatch->setProperty("color", QColor(QStringLiteral("#FF112233")));
        QVERIFY(QMetaObject::invokeMethod(minimalSwatch, "edited"));
        QTRY_COMPARE(winObj->property("minimalColorAction").toMap().value(QStringLiteral("value")).toString(),
                     QStringLiteral("#FF112233"));

        // 2. ColorButton uses its built-in in-window popup even when settings carry extra properties.
        QQuickItem* externalSwatch = nullptr;
        QTRY_VERIFY((externalSwatch = findVisualChild(externalColorRow, QStringLiteral("actionColorSwatchButton")))
                    != nullptr);
        QCOMPARE(externalSwatch->property("picker").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(externalSwatch, "clicked"));
        QTRY_COMPARE(externalSwatch->property("open").toBool(), true);
        QCOMPARE(externalPicker->property("openCount").toInt(), 0);
        externalSwatch->setProperty("color", QColor(QStringLiteral("#FF224466")));
        QVERIFY(QMetaObject::invokeMethod(externalSwatch, "edited"));
        QTRY_COMPARE(winObj->property("externalColorAction").toMap().value(QStringLiteral("value")).toString(),
                     QStringLiteral("#FF224466"));
        QVERIFY(QMetaObject::invokeMethod(externalSwatch, "clicked"));
        QTRY_COMPARE(externalSwatch->property("open").toBool(), false);

        // 3. C++ QVariantList inputs for zoneOrdinals and zoneNames render and append cleanly.
        QQuickItem* ordinalsField = nullptr;
        QQuickItem* namesField = nullptr;
        QQuickItem* addNameCombo = nullptr;
        QTRY_VERIFY((ordinalsField = findVisualChild(snapZoneRow, QStringLiteral("actionZoneOrdinalsField")))
                    != nullptr);
        QTRY_VERIFY((namesField = findVisualChild(snapZoneRow, QStringLiteral("actionZoneNamesField"))) != nullptr);
        QTRY_VERIFY((addNameCombo = findVisualChild(snapZoneRow, QStringLiteral("actionZoneNameAddCombo"))) != nullptr);
        QCOMPARE(ordinalsField->property("text").toString(), QStringLiteral("1, 2"));
        QCOMPARE(namesField->property("text").toString(), QStringLiteral("Editor, Terminal"));
        QCOMPARE(addNameCombo->property("currentIndex").toInt(), -1);

        // Activating "Sidebar" shrinks _addable from 2 to 1; currentIndex stays -1.
        QVERIFY(QMetaObject::invokeMethod(addNameCombo, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(winObj->property("snapZoneAction").toMap().value(QStringLiteral("zoneNames")).toList().size(), 3);
        QCOMPARE(addNameCombo->property("currentIndex").toInt(), -1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void actionRow_typeSwitchIncompatibleChipPresetFallbackAndShaderParamClear()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Layouts
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property var contextAction: ({ "type": "setEngineMode", "mode": "snapping" })
                property var shaderAction: ({
                    "type": "overrideAnimationShader",
                    "event": "window.appearance.open",
                    "effectId": "pack.glow",
                    "presetId": "preset.deleted",
                    "params": { "intensity": 0.8, "radius": 10 }
                })

                property alias contextRow: contextRow
                property alias shaderRow: shaderRow
                property alias presetBridge: animPresets
                property alias focusSink: sinkBtn

                width: 960
                height: 760
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                QtObject {
                    id: animPresets
                    property var rows: [
                        { "id": "preset.vivid", "name": "Vivid Glow" }
                    ]
                    signal presetsChanged(string packId)
                    function presetsFor(packId) { return packId === "pack.glow" ? rows : []; }
                    function effectiveParams(packId, presetId, deltas) {
                        const base = { "intensity": 0.5, "radius": 8 };
                        return Object.assign({}, base, deltas || {});
                    }
                }

                QtObject {
                    id: fakeAnimCtrl
                    property var stockSuppressedEvents: []
                    function eventSections() {
                        return [{
                            "label": "Window",
                            "paths": [
                                { "path": "window.appearance.open", "label": "Window opened", "isCategory": false, "acceptsWindowRules": true }
                            ]
                        }];
                    }
                    function availableShaderEffects() {
                        return [{ "id": "pack.glow", "name": "Phosphor Glow", "category": "Light" }];
                    }
                    function availableShaderEffectsForPath(path) {
                        return availableShaderEffects();
                    }
                    function shaderParameters(effectId) {
                        if (effectId !== "pack.glow")
                            return [];
                        return [
                            { "id": "intensity", "name": "Intensity", "type": "float", "default": 0.5, "min": 0.0, "max": 1.0, "step": 0.05 },
                            { "id": "radius", "name": "Radius", "type": "int", "default": 8, "min": 1, "max": 32, "step": 1 }
                        ];
                    }
                    function isValidEventPath(p) { return p === "window.appearance.open"; }
                    function eventPathAcceptsWindowRules(p) { return true; }
                    function supportsShaderLeg(p) { return true; }
                    function eventLabel(p) { return "Window opened"; }
                }

                QtObject {
                    id: fakeSettings
                    property var layouts: []
                    property var screens: []
                    property int virtualDesktopCount: 1
                    property var virtualDesktopNames: []
                    property bool workspacesAvailable: false
                    property bool workspacesEnabled: false
                    property bool workspacesActive: false
                    property var namedWorkspaces: []
                    property var namedEntryFields: ({ "id": "id", "name": "name" })
                    property var animationPresets: animPresets
                    property var overlayPresets: animPresets
                    property var surfacePresets: animPresets
                    property var animationsController: fakeAnimCtrl
                    property var overlaysPage: null
                    property var decorationPage: null
                    property var algorithmTuning: null
                    property var colorPicker: null
                    property var curvePicker: null
                    property int animationDuration: 220
                    property string defaultLayoutId: ""
                    property string defaultAutotileAlgorithm: ""
                    property bool autoAssignAllLayouts: false
                    property color highlightColor: Theme.accent
                    property color inactiveColor: Theme.muted
                }

                ColumnLayout {
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    spacing: Metrics.space12

                    PushButton {
                        id: sinkBtn
                        text: "Focus Sink"
                    }

                    ActionRow {
                        id: contextRow
                        Layout.fillWidth: true
                        action: win.contextAction
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: fakeSettings
                        matchIsContextOnly: false
                        onActionEdited: updated => win.contextAction = updated
                    }

                    ActionRow {
                        id: shaderRow
                        Layout.fillWidth: true
                        action: win.shaderAction
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: fakeSettings
                        matchIsContextOnly: false
                        onActionEdited: updated => win.shaderAction = updated
                    }
                }
            }
        )");

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/ActionRowDeepHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* contextRow = winObj->property("contextRow").value<QQuickItem*>();
        auto* shaderRow = winObj->property("shaderRow").value<QQuickItem*>();
        QObject* presetBridge = winObj->property("presetBridge").value<QObject*>();
        auto* focusSink = winObj->property("focusSink").value<QQuickItem*>();
        QVERIFY(contextRow != nullptr);
        QVERIFY(shaderRow != nullptr);
        QVERIFY(presetBridge != nullptr);
        QVERIFY(focusSink != nullptr);

        // 1. incompatibleChip is keyboard-focusable and exposes its tooltip on activeFocus.
        QQuickItem* chip = nullptr;
        QTRY_VERIFY((chip = findVisualChild(contextRow, QStringLiteral("actionIncompatibleChip"))) != nullptr);
        QCOMPARE(chip->isVisible(), true);
        QCOMPARE(chip->property("activeFocusOnTab").toBool(), true);
        QObject* chipTip = chip->findChild<QObject*>(QStringLiteral("actionIncompatibleTip"));
        QVERIFY(chipTip != nullptr);
        QCOMPARE(chipTip->property("visible").toBool(), false);
        chip->forceActiveFocus();
        QTRY_VERIFY(chip->hasActiveFocus());
        QTRY_COMPARE(chipTip->property("visible").toBool(), true);
        focusSink->forceActiveFocus();
        QTRY_VERIFY(!chip->hasActiveFocus());
        QTRY_COMPARE(chipTip->property("visible").toBool(), false);

        // 2. Switching action type via actionTypeCombo seeds default payload and hides incompatibleChip.
        QQuickItem* typeCombo = findVisualChild(contextRow, QStringLiteral("actionTypeCombo"));
        QVERIFY(typeCombo != nullptr);
        const QVariantList sortedTypes = typeCombo->property("model").toList();
        int opacityIdx = -1;
        for (int i = 0; i < sortedTypes.size(); ++i) {
            if (sortedTypes[i].toMap().value(QStringLiteral("id")).toString() == QStringLiteral("setOpacity")) {
                opacityIdx = i;
                break;
            }
        }
        QVERIFY(opacityIdx >= 0);
        QVERIFY(QMetaObject::invokeMethod(typeCombo, "activated", Q_ARG(int, opacityIdx)));
        QTRY_COMPARE(winObj->property("contextAction").toMap().value(QStringLiteral("type")).toString(),
                     QStringLiteral("setOpacity"));
        QTRY_COMPARE(chip->isVisible(), false);

        // 3. ActionPresetEditor shows "Missing preset" for unknown presetId, then refreshes on presetsChanged.
        QQuickItem* presetCombo = nullptr;
        QTRY_VERIFY((presetCombo = findVisualChild(shaderRow, QStringLiteral("actionPresetCombo"))) != nullptr);
        QTRY_COMPARE(presetCombo->property("displayText").toString(), QStringLiteral("Missing preset"));

        QVariantList updatedRows = presetBridge->property("rows").toList();
        QVariantMap recovered;
        recovered.insert(QStringLiteral("id"), QStringLiteral("preset.deleted"));
        recovered.insert(QStringLiteral("name"), QStringLiteral("Recovered Glow"));
        updatedRows.append(recovered);
        presetBridge->setProperty("rows", updatedRows);
        QVERIFY(QMetaObject::invokeMethod(presetBridge, "presetsChanged", Q_ARG(QString, QStringLiteral("pack.glow"))));
        QTRY_COMPARE(presetCombo->property("displayText").toString(), QStringLiteral("Recovered Glow"));

        // 4. ActionShaderParamsEditor single-param clear (paramResetRequested) deletes only the cleared param.
        QQuickItem* shaderParams = nullptr;
        QTRY_VERIFY((shaderParams = findVisualChild(shaderRow, QStringLiteral("actionShaderParamsEditor"))) != nullptr);
        QQuickItem* intensityRow = nullptr;
        QTRY_VERIFY((intensityRow = findVisualChild(shaderParams, QStringLiteral("paramRow_intensity"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(intensityRow, "reset"));
        QTRY_VERIFY(!winObj->property("shaderAction")
                         .toMap()
                         .value(QStringLiteral("params"))
                         .toMap()
                         .contains(QStringLiteral("intensity")));
        QCOMPARE(winObj->property("shaderAction")
                     .toMap()
                     .value(QStringLiteral("params"))
                     .toMap()
                     .value(QStringLiteral("radius"))
                     .toInt(),
                 10);

        // 5. ActionShaderParamsEditor randomize emits rolled params within schema bounds.
        QQuickItem* randomizeBtn = findVisualChild(shaderParams, QStringLiteral("randomizeParamsButton"));
        QVERIFY(randomizeBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(randomizeBtn, "clicked"));
        QTRY_VERIFY(winObj->property("shaderAction")
                        .toMap()
                        .value(QStringLiteral("params"))
                        .toMap()
                        .contains(QStringLiteral("intensity")));
        const QVariantMap rolled = winObj->property("shaderAction").toMap().value(QStringLiteral("params")).toMap();
        QVERIFY(rolled.contains(QStringLiteral("radius")));
        const double rolledIntensity = rolled.value(QStringLiteral("intensity")).toDouble();
        const int rolledRadius = rolled.value(QStringLiteral("radius")).toInt();
        QVERIFY(rolledIntensity >= 0.0 && rolledIntensity <= 1.0);
        QVERIFY(rolledRadius >= 1 && rolledRadius <= 32);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void ruleViews_matchExpressionViewAndActionListViewResolveLabels()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Layouts
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property bool darkMode: true
                property alias contentRoot: col

                width: 920
                height: 600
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

                QtObject {
                    id: fakeSettings
                    property var screens: [
                        { "name": "DP-1", "displayLabel": "Dell U2723QE · DP-1", "isPrimary": true }
                    ]
                    property var activities: []
                    property var activeLayoutMatchOptions: []
                    property var virtualDesktopNames: ["Main", "Work"]
                    property var layouts: []
                    property var animationsController: null
                    property var overlaysPage: null
                    property var decorationPage: null
                    property var animationPresets: null
                    property var overlayPresets: null
                    property var namedWorkspaces: [{ "id": "{w1}", "name": "Dev" }]
                    property var namedEntryFields: ({ "id": "id", "name": "name" })
                }

                ColumnLayout {
                    id: col
                    x: Metrics.space24
                    y: Metrics.space24
                    width: win.width - 2 * Metrics.space24
                    spacing: Metrics.space12

                    MatchExpressionView {
                        objectName: "matchExpressionView"
                        Layout.fillWidth: true
                        controller: win.ruleController
                        matchFieldOptions: win.ruleController.matchFields()
                        appSettings: fakeSettings
                        matchJson: ({
                            "all": [
                                { "field": "appId", "op": "equals", "value": "firefox" },
                                { "field": "screenId", "op": "equals", "value": "DP-1" },
                                {
                                    "any": [
                                        { "field": "isFullscreen", "op": "equals", "value": true },
                                        { "field": "screenWidth", "op": "greaterThan", "value": 2560 }
                                    ]
                                }
                            ]
                        })
                    }

                    ActionListView {
                        Layout.fillWidth: true
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: fakeSettings
                        actionsJson: [
                            { "type": "setOpacity", "value": 0.9 },
                            { "type": "setBorderColorActive", "value": "accent" },
                            { "type": "routeToDesktop", "targetDesktop": 2 },
                            { "type": "snapToZone", "zones": [1, 2], "zoneNames": ["Editor"] }
                        ]
                    }
                }
            }
        )");

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/RuleViewsHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* contentRoot = winObj->property("contentRoot").value<QQuickItem*>();
        QVERIFY(contentRoot != nullptr);

        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("firefox")) != nullptr);
        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("Dell U2723QE · DP-1 · Primary")) != nullptr);
        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("On")) != nullptr);
        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("90%")) != nullptr);
        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("Accent")) != nullptr);
        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("2: Work")) != nullptr);
        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("1, 2")) != nullptr);
        QTRY_VERIFY(findTextItem(contentRoot, QStringLiteral("“Editor”")) != nullptr);

        // Depth >= 2 MatchExpressionView delegates flatten QVariantList ancestorIsLastChild cleanly.
        QQuickItem* matchView = findVisualChild(contentRoot, QStringLiteral("matchExpressionView"));
        QVERIFY(matchView != nullptr);
        QList<QQuickItem*> delegates;
        QTRY_VERIFY((delegates = findAllVisualChildren(matchView, QStringLiteral("matchViewDelegate"))).size() >= 6);
        bool sawDepthAtLeastTwo = false;
        for (QQuickItem* del : delegates) {
            const int depth = del->property("depth").toInt();
            const int effectiveDepth = del->property("_effectiveDepth").toInt();
            const QVariantList effectiveAncestors = del->property("_effectiveAncestors").toList();
            QCOMPARE(effectiveAncestors.size(), effectiveDepth);
            if (depth >= 2) {
                sawDepthAtLeastTwo = true;
            }
        }
        QVERIFY(sawDepthAtLeastTwo);

        // Toggle light scheme cleanly with zero warnings.
        winObj->setProperty("darkMode", false);
        QCoreApplication::processEvents();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void actionParamEditors_invertedBoolSwitchAndReadOnlyListRoundTrip()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Layouts
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property var hideTitleBarAction: ({ "type": "setHideTitleBar", "value": true })
                property var singleTabAction: ({ "type": "setTabIndicatorHideWhenSingleTab", "value": true })
                property var borderVisibleAction: ({ "type": "setBorderVisible", "value": true })

                property alias hideTitleBarRow: hideTitleBarRow
                property alias singleTabRow: singleTabRow
                property alias borderVisibleRow: borderVisibleRow
                property alias hideTitleBarReadOnly: hideTitleBarReadOnly
                property alias singleTabReadOnly: singleTabReadOnly
                property alias borderVisibleReadOnly: borderVisibleReadOnly

                width: 960
                height: 700
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                QtObject {
                    id: minimalSettings
                }

                ColumnLayout {
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    spacing: Metrics.space12

                    ActionRow {
                        id: hideTitleBarRow
                        Layout.fillWidth: true
                        action: win.hideTitleBarAction
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: minimalSettings
                        matchIsContextOnly: false
                        onActionEdited: updated => win.hideTitleBarAction = updated
                    }

                    ActionRow {
                        id: singleTabRow
                        Layout.fillWidth: true
                        action: win.singleTabAction
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: minimalSettings
                        matchIsContextOnly: true
                        onActionEdited: updated => win.singleTabAction = updated
                    }

                    ActionRow {
                        id: borderVisibleRow
                        Layout.fillWidth: true
                        action: win.borderVisibleAction
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: minimalSettings
                        matchIsContextOnly: false
                        onActionEdited: updated => win.borderVisibleAction = updated
                    }

                    ActionListView {
                        id: hideTitleBarReadOnly
                        Layout.fillWidth: true
                        actionTypeOptions: win.ruleController.actionTypes()
                        actionsJson: [win.hideTitleBarAction]
                    }

                    ActionListView {
                        id: singleTabReadOnly
                        Layout.fillWidth: true
                        actionTypeOptions: win.ruleController.actionTypes()
                        actionsJson: [win.singleTabAction]
                    }

                    ActionListView {
                        id: borderVisibleReadOnly
                        Layout.fillWidth: true
                        actionTypeOptions: win.ruleController.actionTypes()
                        actionsJson: [win.borderVisibleAction]
                    }
                }
            }
        )");

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/InvertedBoolHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* hideTitleBarRow = winObj->property("hideTitleBarRow").value<QQuickItem*>();
        auto* singleTabRow = winObj->property("singleTabRow").value<QQuickItem*>();
        auto* borderVisibleRow = winObj->property("borderVisibleRow").value<QQuickItem*>();
        auto* hideTitleBarReadOnly = winObj->property("hideTitleBarReadOnly").value<QQuickItem*>();
        auto* singleTabReadOnly = winObj->property("singleTabReadOnly").value<QQuickItem*>();
        auto* borderVisibleReadOnly = winObj->property("borderVisibleReadOnly").value<QQuickItem*>();
        QVERIFY(hideTitleBarRow != nullptr);
        QVERIFY(singleTabRow != nullptr);
        QVERIFY(borderVisibleRow != nullptr);
        QVERIFY(hideTitleBarReadOnly != nullptr);
        QVERIFY(singleTabReadOnly != nullptr);
        QVERIFY(borderVisibleReadOnly != nullptr);

        // 1. SetHideTitleBar ("Title bar"): wire true => UI unchecked / "Hide title bars" / read-only "Off".
        QQuickItem* titleSwitch = nullptr;
        QTRY_VERIFY((titleSwitch = findVisualChild(hideTitleBarRow, QStringLiteral("actionBoolParamSwitch")))
                    != nullptr);
        QCOMPARE(titleSwitch->property("checked").toBool(), false);
        QCOMPARE(titleSwitch->property("text").toString(), QStringLiteral("Hide title bars"));
        QTRY_VERIFY(findTextItem(hideTitleBarReadOnly, QStringLiteral("Off")) != nullptr);

        // Toggling UI ON writes wire value=false and updates captions & read-only pill to "On".
        titleSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(titleSwitch, "toggled"));
        QTRY_COMPARE(winObj->property("hideTitleBarAction").toMap().value(QStringLiteral("value")).toBool(), false);
        QCOMPARE(titleSwitch->property("checked").toBool(), true);
        QCOMPARE(titleSwitch->property("text").toString(), QStringLiteral("Show title bars"));
        QTRY_VERIFY(findTextItem(hideTitleBarReadOnly, QStringLiteral("On")) != nullptr);

        // Toggling UI OFF again round-trips wire value=true.
        titleSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(titleSwitch, "toggled"));
        QTRY_COMPARE(winObj->property("hideTitleBarAction").toMap().value(QStringLiteral("value")).toBool(), true);
        QTRY_VERIFY(findTextItem(hideTitleBarReadOnly, QStringLiteral("Off")) != nullptr);

        // 2. SetTabIndicatorHideWhenSingleTab ("Include single-window columns"): wire true => UI unchecked / "Off".
        QQuickItem* singleTabSwitch = nullptr;
        QTRY_VERIFY((singleTabSwitch = findVisualChild(singleTabRow, QStringLiteral("actionBoolParamSwitch")))
                    != nullptr);
        QCOMPARE(singleTabSwitch->property("checked").toBool(), false);
        QCOMPARE(singleTabSwitch->property("text").toString(),
                 QStringLiteral("Hide the tab indicator for a single tab"));
        QTRY_VERIFY(findTextItem(singleTabReadOnly, QStringLiteral("Off")) != nullptr);

        // Toggling UI ON writes wire value=false and shows positive state.
        singleTabSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(singleTabSwitch, "toggled"));
        QTRY_COMPARE(winObj->property("singleTabAction").toMap().value(QStringLiteral("value")).toBool(), false);
        QCOMPARE(singleTabSwitch->property("checked").toBool(), true);
        QCOMPARE(singleTabSwitch->property("text").toString(),
                 QStringLiteral("Show the tab indicator for a single tab"));
        QTRY_VERIFY(findTextItem(singleTabReadOnly, QStringLiteral("On")) != nullptr);

        // Toggling UI OFF again round-trips wire value=true.
        singleTabSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(singleTabSwitch, "toggled"));
        QTRY_COMPARE(winObj->property("singleTabAction").toMap().value(QStringLiteral("value")).toBool(), true);
        QTRY_VERIFY(findTextItem(singleTabReadOnly, QStringLiteral("Off")) != nullptr);

        // 3. Non-inverted bool control (SetBorderVisible): wire true => UI checked / "Show border" / read-only "On".
        QQuickItem* borderSwitch = nullptr;
        QTRY_VERIFY((borderSwitch = findVisualChild(borderVisibleRow, QStringLiteral("actionBoolParamSwitch")))
                    != nullptr);
        QCOMPARE(borderSwitch->property("checked").toBool(), true);
        QCOMPARE(borderSwitch->property("text").toString(), QStringLiteral("Show border"));
        QTRY_VERIFY(findTextItem(borderVisibleReadOnly, QStringLiteral("On")) != nullptr);

        borderSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(borderSwitch, "toggled"));
        QTRY_COMPARE(winObj->property("borderVisibleAction").toMap().value(QStringLiteral("value")).toBool(), false);
        QTRY_VERIFY(findTextItem(borderVisibleReadOnly, QStringLiteral("Off")) != nullptr);

        // 4. ActionRow._payloadForType invertBool carry-over guard on action-type switches.
        const auto switchActionType = [](QQuickItem* row, const QString& targetType) {
            QQuickItem* typeCombo = findVisualChild(row, QStringLiteral("actionTypeCombo"));
            QVERIFY(typeCombo != nullptr);
            const QVariantList sortedTypes = typeCombo->property("model").toList();
            int targetIdx = -1;
            for (int i = 0; i < sortedTypes.size(); ++i) {
                if (sortedTypes[i].toMap().value(QStringLiteral("id")).toString() == targetType) {
                    targetIdx = i;
                    break;
                }
            }
            QVERIFY2(targetIdx >= 0, qPrintable(targetType));
            QVERIFY(QMetaObject::invokeMethod(typeCombo, "activated", Q_ARG(int, targetIdx)));
        };

        // (a) setBorderVisible (value: false, UI Off) -> setHideTitleBar does NOT carry over false;
        // lands on default value: true (UI Off).
        switchActionType(borderVisibleRow, QStringLiteral("setHideTitleBar"));
        QTRY_COMPARE(winObj->property("borderVisibleAction").toMap().value(QStringLiteral("type")).toString(),
                     QStringLiteral("setHideTitleBar"));
        QCOMPARE(winObj->property("borderVisibleAction").toMap().value(QStringLiteral("value")).toBool(), true);
        QQuickItem* switchedToHideSwitch = nullptr;
        QTRY_VERIFY((switchedToHideSwitch = findVisualChild(borderVisibleRow, QStringLiteral("actionBoolParamSwitch")))
                    != nullptr);
        QCOMPARE(switchedToHideSwitch->property("checked").toBool(), false);
        QTRY_VERIFY(findTextItem(borderVisibleReadOnly, QStringLiteral("Off")) != nullptr);

        // (b) setHideTitleBar (value: false, UI On) -> setBorderVisible does NOT carry over false;
        // lands on default value: true (UI On).
        titleSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(titleSwitch, "toggled"));
        QTRY_COMPARE(winObj->property("hideTitleBarAction").toMap().value(QStringLiteral("value")).toBool(), false);
        switchActionType(hideTitleBarRow, QStringLiteral("setBorderVisible"));
        QTRY_COMPARE(winObj->property("hideTitleBarAction").toMap().value(QStringLiteral("type")).toString(),
                     QStringLiteral("setBorderVisible"));
        QCOMPARE(winObj->property("hideTitleBarAction").toMap().value(QStringLiteral("value")).toBool(), true);
        QQuickItem* switchedToBorderSwitch = nullptr;
        QTRY_VERIFY((switchedToBorderSwitch = findVisualChild(hideTitleBarRow, QStringLiteral("actionBoolParamSwitch")))
                    != nullptr);
        QCOMPARE(switchedToBorderSwitch->property("checked").toBool(), true);
        QTRY_VERIFY(findTextItem(hideTitleBarReadOnly, QStringLiteral("On")) != nullptr);

        // (c) setHideTitleBar (value: false, UI On) -> setTabIndicatorHideWhenSingleTab DOES carry over
        // value: false (both invertBool: true, UI On preserved).
        switchedToHideSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(switchedToHideSwitch, "toggled"));
        QTRY_COMPARE(winObj->property("borderVisibleAction").toMap().value(QStringLiteral("value")).toBool(), false);
        switchActionType(borderVisibleRow, QStringLiteral("setTabIndicatorHideWhenSingleTab"));
        QTRY_COMPARE(winObj->property("borderVisibleAction").toMap().value(QStringLiteral("type")).toString(),
                     QStringLiteral("setTabIndicatorHideWhenSingleTab"));
        QCOMPARE(winObj->property("borderVisibleAction").toMap().value(QStringLiteral("value")).toBool(), false);
        QQuickItem* switchedToSingleTabSwitch = nullptr;
        QTRY_VERIFY(
            (switchedToSingleTabSwitch = findVisualChild(borderVisibleRow, QStringLiteral("actionBoolParamSwitch")))
            != nullptr);
        QCOMPARE(switchedToSingleTabSwitch->property("checked").toBool(), true);
        QTRY_VERIFY(findTextItem(borderVisibleReadOnly, QStringLiteral("On")) != nullptr);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void matchLeafEditor_accessibleNamesAndPlaceholdersMatchFieldLabels()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QByteArray qml = QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Layouts
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property var leafNode: ({ "field": "virtualDesktop", "op": "equals", "value": "" })
                property alias leafEditor: leafEditor

                function findValueCombo(item) {
                    if (!item)
                        return null;
                    if (item.placeholderText !== undefined && item.picked !== undefined)
                        return item;
                    const kids = item.children || [];
                    for (let i = 0; i < kids.length; ++i) {
                        const found = findValueCombo(kids[i]);
                        if (found)
                            return found;
                    }
                    return null;
                }

                function currentPlaceholder() {
                    const c = findValueCombo(leafEditor);
                    return c ? String(c.placeholderText) : "";
                }

                function currentAccessibleName() {
                    const c = findValueCombo(leafEditor);
                    return c ? String(c.Accessible.name) : "";
                }

                width: 900
                height: 400
                visible: true
                color: Theme.surface

                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                }

                QtObject {
                    id: fakeSettings
                    property var screens: []
                    property var activities: []
                    property var activeLayoutMatchOptions: []
                    property int virtualDesktopCount: 2
                    property var virtualDesktopNames: ["Main", "Work"]
                    property var windowPicker: null
                }

                MatchLeafEditor {
                    id: leafEditor
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    node: win.leafNode
                    controller: win.ruleController
                    appSettings: fakeSettings
                    fieldOptions: win.ruleController.matchFields()
                    widestOperatorTextWidth: 100
                }
            }
        )");

        QVariantMap initProps;
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        auto winObj = createQmlObject(engine, qml, QStringLiteral("qrc:/test/MatchLeafA11yHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* leafEditor = winObj->property("leafEditor").value<QQuickItem*>();
        QVERIFY(leafEditor != nullptr);

        struct Case
        {
            const char* wire;
            const char* accessibleName;
            const char* placeholder;
        };
        const QList<Case> cases = {
            {"virtualDesktop", "Workspace", "Choose a workspace…"},
            {"screenId", "Screen", "Choose a screen…"},
            {"mode", "Mode", "Choose a mode…"},
            {"screenAspectRatio", "Screen shape", "Choose a screen shape…"},
            {"colorScheme", "Dark mode", "Choose light or dark…"},
            {"activeLayout", "Layout", "Choose a layout…"},
        };

        for (const Case& c : cases) {
            winObj->setProperty("leafNode",
                                QVariantMap{{QStringLiteral("field"), QString::fromLatin1(c.wire)},
                                            {QStringLiteral("op"), QStringLiteral("equals")},
                                            {QStringLiteral("value"), QString()}});
            QVariant placeholder;
            QVariant accName;
            QTRY_VERIFY2(
                [&]() {
                    QMetaObject::invokeMethod(winObj.get(), "currentPlaceholder", Q_RETURN_ARG(QVariant, placeholder));
                    QMetaObject::invokeMethod(winObj.get(), "currentAccessibleName", Q_RETURN_ARG(QVariant, accName));
                    return placeholder.toString() == QString::fromUtf8(c.placeholder)
                        && accName.toString() == QString::fromUtf8(c.accessibleName);
                }(),
                qPrintable(QStringLiteral("%1: placeholder='%2' accessibleName='%3'")
                               .arg(QString::fromLatin1(c.wire), placeholder.toString(), accName.toString())));
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void renderScreenshots_darkAndLight()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        const QString renderDir = qEnvironmentVariable("PHOSPHOR_RENDER_DIR");
        if (!renderDir.isEmpty()) {
            QDir().mkpath(renderDir);
        }

        const auto setScheme = [&](bool dark) {
            const QByteArray schemeQml = QByteArrayLiteral(R"(
                import QtQuick
                import Phosphor.Design
                QtObject {
                    property bool darkMode: true
                    Component.onCompleted: {
                        Motion.reduced = true;
                        Theme.followDesktop = false;
                        Theme.scheme = darkMode ? "dark" : "light";
                    }
                }
            )");
            QVariantMap props;
            props.insert(QStringLiteral("darkMode"), dark);
            auto setter = createQmlObject(engine, schemeQml, QStringLiteral("qrc:/test/SetScheme.qml"), props);
            QVERIFY(setter != nullptr);
            QCoreApplication::processEvents();
        };

        const auto captureScene = [&](const QByteArray& qml, const QString& url, bool dark, const QString& fileName) {
            setScheme(dark);
            if (QTest::currentTestFailed())
                return;
            QVariantMap initProps;
            initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
            initProps.insert(QStringLiteral("darkMode"), dark);
            auto winObj = createQmlObject(engine, qml, url, initProps);
            QVERIFY2(winObj != nullptr, qPrintable(fileName));
            auto* window = qobject_cast<QQuickWindow*>(winObj.get());
            QVERIFY2(window != nullptr, qPrintable(fileName));
            QVERIFY2(QTest::qWaitForWindowExposed(window), qPrintable(fileName));
            QTest::qWait(50);
            QCoreApplication::processEvents();

            const QImage img = window->grabWindow();
            QVERIFY2(!img.isNull(), qPrintable(fileName));
            QVERIFY2(imageHasVisualVariance(img), qPrintable(QStringLiteral("Blank render: ") + fileName));
            if (!renderDir.isEmpty()) {
                const QString outPath = renderDir + QLatin1Char('/') + fileName;
                QVERIFY2(img.save(outPath), qPrintable(outPath));
            }
        };

        const QByteArray matchEditorQml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property bool darkMode: true
                width: 960
                height: 520
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = darkMode ? "dark" : "light";
                }
                QtObject {
                    id: fakeSettings
                    property var screens: [
                        { "name": "DP-1", "displayLabel": "Dell U2723QE · DP-1", "isPrimary": true, "width": 3840, "height": 2160 }
                    ]
                    property var activities: [{ "id": "act-1", "name": "Work" }]
                    property int virtualDesktopCount: 3
                    property var virtualDesktopNames: ["Main", "Code", "Comms"]
                    property var activeLayoutMatchOptions: []
                    property var windowPicker: null
                }
                Rectangle {
                    x: Metrics.pageMargin
                    y: Metrics.pageMargin
                    width: win.width - 2 * Metrics.pageMargin
                    height: editor.implicitHeight + 2 * Metrics.padCard
                    radius: Metrics.radiusCard
                    color: Theme.card
                    border.width: Metrics.lineWidth
                    border.color: Theme.line
                    MatchExpressionEditor {
                        id: editor
                        x: Metrics.padCard
                        y: Metrics.padCard
                        width: parent.width - 2 * Metrics.padCard
                        node: ({
                            "all": [
                                { "field": "appId", "op": "equals", "value": "firefox" },
                                { "field": "screenId", "op": "equals", "value": "DP-1" },
                                {
                                    "any": [
                                        { "field": "isFullscreen", "op": "equals", "value": true },
                                        { "field": "screenWidth", "op": "greaterThan", "value": 2560 }
                                    ]
                                }
                            ]
                        })
                        controller: win.ruleController
                        appSettings: fakeSettings
                        matchFieldOptions: win.ruleController.matchFields()
                        widestOperatorTextWidth: 110
                        removable: false
                    }
                }
            }
        )");

        const QByteArray actionListQml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property bool darkMode: true
                width: 960
                height: 620
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = darkMode ? "dark" : "light";
                }
                QtObject {
                    id: fakeSettings
                    property var layouts: [
                        { "id": "{11111111-1111-1111-1111-111111111111}", "displayName": "3 Columns", "category": 0, "zoneCount": 3, "zones": [] }
                    ]
                    property var screens: [
                        { "name": "DP-1", "displayLabel": "Dell U2723QE · DP-1", "isPrimary": true }
                    ]
                    property int virtualDesktopCount: 3
                    property var virtualDesktopNames: ["Main", "Work", "Comms"]
                    property bool workspacesAvailable: true
                    property bool workspacesEnabled: true
                    property bool workspacesActive: true
                    property var namedWorkspaces: [{ "id": "{aaaa}", "name": "Dev" }]
                    property var namedEntryFields: ({ "id": "id", "name": "name" })
                    property var animationPresets: null
                    property var overlayPresets: null
                    property var surfacePresets: null
                    property var animationsController: null
                    property var overlaysPage: null
                    property var decorationPage: null
                    property var algorithmTuning: null
                    property var colorPicker: null
                    property var curvePicker: null
                    property int animationDuration: 220
                    property string defaultLayoutId: ""
                    property string defaultAutotileAlgorithm: ""
                    property bool autoAssignAllLayouts: false
                    property color highlightColor: Theme.accent
                    property color inactiveColor: Theme.muted
                }
                Rectangle {
                    x: Metrics.pageMargin
                    y: Metrics.pageMargin
                    width: win.width - 2 * Metrics.pageMargin
                    height: listEditor.implicitHeight + 2 * Metrics.padCard
                    radius: Metrics.radiusCard
                    color: Theme.card
                    border.width: Metrics.lineWidth
                    border.color: Theme.line
                    ActionListEditor {
                        id: listEditor
                        x: Metrics.padCard
                        y: Metrics.padCard
                        width: parent.width - 2 * Metrics.padCard
                        actions: [
                            { "type": "setOpacity", "value": 0.92 },
                            { "type": "setBorderColorActive", "value": "#FF3B82F6" },
                            { "type": "routeToScreen", "targetScreenId": "DP-1" },
                            { "type": "routeToDesktop", "targetDesktop": 2 },
                            { "type": "snapToZone", "zones": [1, 2], "zoneNames": ["Editor"] }
                        ]
                        controller: win.ruleController
                        actionTypeOptions: win.ruleController.actionTypes()
                        appSettings: fakeSettings
                        matchIsContextOnly: false
                    }
                }
            }
        )");

        const QByteArray windowPickerQml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property bool darkMode: true
                width: 680
                height: 540
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = darkMode ? "dark" : "light";
                    picker.openForApps();
                }
                QtObject {
                    id: fakeWindows
                    signal available(var windows)
                    signal timedOut()
                    function cached() {
                        return [
                            { "appName": "firefox", "windowClass": "org.mozilla.firefox", "rawWindowClass": "navigator firefox", "desktopFile": "org.mozilla.firefox.desktop", "caption": "Phosphor Documentation" },
                            { "appName": "alacritty", "windowClass": "Alacritty", "rawWindowClass": "Alacritty Alacritty", "desktopFile": "Alacritty.desktop", "caption": "Terminal — workspace" },
                            { "appName": "dolphin", "windowClass": "org.kde.dolphin", "rawWindowClass": "dolphin dolphin", "desktopFile": "org.kde.dolphin.desktop", "caption": "Projects — Dolphin" },
                            { "appName": "", "windowClass": "", "rawWindowClass": "", "desktopFile": "", "caption": "Classless Dialog" }
                        ];
                    }
                    function request() {}
                }
                WindowPickerDialog {
                    id: picker
                    runningWindows: fakeWindows
                }
            }
        )");

        const QByteArray ruleViewsQml = QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Layouts
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property var ruleController
                property bool darkMode: true
                width: 960
                height: 560
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Motion.reduced = true;
                    Theme.followDesktop = false;
                    Theme.scheme = darkMode ? "dark" : "light";
                }
                QtObject {
                    id: fakeSettings
                    property var screens: [
                        { "name": "DP-1", "displayLabel": "Dell U2723QE · DP-1", "isPrimary": true }
                    ]
                    property var activities: []
                    property var activeLayoutMatchOptions: []
                    property var virtualDesktopNames: ["Main", "Work", "Comms"]
                    property var layouts: []
                    property var animationsController: null
                    property var overlaysPage: null
                    property var decorationPage: null
                    property var animationPresets: null
                    property var overlayPresets: null
                    property var namedWorkspaces: [{ "id": "{w1}", "name": "Dev" }]
                    property var namedEntryFields: ({ "id": "id", "name": "name" })
                }
                Rectangle {
                    x: Metrics.pageMargin
                    y: Metrics.pageMargin
                    width: win.width - 2 * Metrics.pageMargin
                    height: col.implicitHeight + 2 * Metrics.padCard
                    radius: Metrics.radiusCard
                    color: Theme.card
                    border.width: Metrics.lineWidth
                    border.color: Theme.line
                    ColumnLayout {
                        id: col
                        x: Metrics.padCard
                        y: Metrics.padCard
                        width: parent.width - 2 * Metrics.padCard
                        spacing: Metrics.space8

                        Chip {
                            text: "WHEN"
                            tone: "accent"
                        }

                        MatchExpressionView {
                            Layout.fillWidth: true
                            controller: win.ruleController
                            matchFieldOptions: win.ruleController.matchFields()
                            appSettings: fakeSettings
                            matchJson: ({
                                "all": [
                                    { "field": "appId", "op": "equals", "value": "firefox" },
                                    { "field": "screenId", "op": "equals", "value": "DP-1" },
                                    {
                                        "any": [
                                            { "field": "isFullscreen", "op": "equals", "value": true },
                                            { "field": "screenWidth", "op": "greaterThan", "value": 2560 }
                                        ]
                                    }
                                ]
                            })
                        }

                        Chip {
                            Layout.topMargin: Metrics.space8
                            text: "THEN"
                            tone: "accent"
                        }

                        ActionListView {
                            Layout.fillWidth: true
                            actionTypeOptions: win.ruleController.actionTypes()
                            appSettings: fakeSettings
                            actionsJson: [
                                { "type": "setOpacity", "value": 0.92 },
                                { "type": "setBorderColorActive", "value": "#FF3B82F6" },
                                { "type": "routeToDesktop", "targetDesktop": 2 },
                                { "type": "snapToZone", "zones": [1, 2], "zoneNames": ["Editor"] }
                            ]
                        }
                    }
                }
            }
        )");

        captureScene(matchEditorQml, QStringLiteral("qrc:/test/RenderMatchEditorDark.qml"), true,
                     QStringLiteral("match-expression-editor-dark.png"));
        if (QTest::currentTestFailed())
            return;
        captureScene(matchEditorQml, QStringLiteral("qrc:/test/RenderMatchEditorLight.qml"), false,
                     QStringLiteral("match-expression-editor-light.png"));
        if (QTest::currentTestFailed())
            return;

        captureScene(actionListQml, QStringLiteral("qrc:/test/RenderActionListDark.qml"), true,
                     QStringLiteral("action-list-editor-dark.png"));
        if (QTest::currentTestFailed())
            return;
        captureScene(actionListQml, QStringLiteral("qrc:/test/RenderActionListLight.qml"), false,
                     QStringLiteral("action-list-editor-light.png"));
        if (QTest::currentTestFailed())
            return;

        captureScene(windowPickerQml, QStringLiteral("qrc:/test/RenderWindowPickerDark.qml"), true,
                     QStringLiteral("window-picker-dialog-dark.png"));
        if (QTest::currentTestFailed())
            return;
        captureScene(windowPickerQml, QStringLiteral("qrc:/test/RenderWindowPickerLight.qml"), false,
                     QStringLiteral("window-picker-dialog-light.png"));
        if (QTest::currentTestFailed())
            return;

        captureScene(ruleViewsQml, QStringLiteral("qrc:/test/RenderRuleViewsDark.qml"), true,
                     QStringLiteral("rule-views-dark.png"));
        if (QTest::currentTestFailed())
            return;
        captureScene(ruleViewsQml, QStringLiteral("qrc:/test/RenderRuleViewsLight.qml"), false,
                     QStringLiteral("rule-views-light.png"));
        if (QTest::currentTestFailed())
            return;

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementRulesEditors)
#include "test_placement_rules_editors.moc"
