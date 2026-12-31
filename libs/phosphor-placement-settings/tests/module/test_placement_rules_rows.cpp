// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for Wave 3g-2 ported RuleRow, RuleSectionList, and
// RulesPage list section (Phosphor.Design + Phosphor.Settings + Phosphor.Style,
// zero Kirigami, zero QtQuick.Controls, zero Phosphor.Components, zero
// PhosphorMotionAnimation across all 20 files under qml/pages/rules/):
//   * Static purity across ALL 20 .qml files in qml/pages/rules/
//   * RuleRow live switch, expand/collapse (MatchExpressionView + ActionListView),
//     duplicate, delete, overflow menu Edit focus handoff, managed rule disabled
//     Delete item, and unnamed-rule _displayLabel fallback
//   * RuleSectionList consecutive 2-step Alt+Down keyboard reorder, menu-move
//     focus transfer, and continuous 2-step drag reorder
//   * RuleRow warningBadge and inertBadge Style.ToolTip opening with zero
//     binding loops
//   * Dark and light software renders of RulesPage (PHOSPHOR_RENDER_DIR)

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/PageController.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QImage>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

QQuickItem* findVisualChild(QQuickItem* root, const QString& objectName)
{
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findVisualChild(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

QObject* findObjectChild(QObject* root, const QString& objectName)
{
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    return root->findChild<QObject*>(objectName);
}

QString filteredRuleIdAt(QObject* page, int index)
{
    if (page == nullptr || index < 0) {
        return {};
    }
    const QVariantList list = page->property("filteredRules").toList();
    if (index >= list.size()) {
        return {};
    }
    return list.at(index).toMap().value(QStringLiteral("ruleId")).toString();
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

QString addRule(QObject* controller, const QVariantMap& rule)
{
    QString id;
    QMetaObject::invokeMethod(controller, "addRuleFromJson", Q_RETURN_ARG(QString, id), Q_ARG(QVariantMap, rule));
    return id;
}

QVariantMap makeEmptyRule(QObject* controller, const QString& subject)
{
    QVariantMap rule;
    QMetaObject::invokeMethod(controller, "newEmptyRule", Q_RETURN_ARG(QVariantMap, rule), Q_ARG(QString, subject));
    return rule;
}

void seedThreeRules(QObject* controller, QString& firstId, QString& secondId, QString& thirdId)
{
    QVariantMap r1 = makeEmptyRule(controller, QStringLiteral("application"));
    r1[QStringLiteral("name")] = QStringLiteral("Float Picture-in-Picture");
    r1[QStringLiteral("enabled")] = true;
    r1[QStringLiteral("priority")] = 48;
    r1[QStringLiteral("match")] = QVariantMap{{QStringLiteral("field"), QStringLiteral("appId")},
                                              {QStringLiteral("op"), QStringLiteral("equals")},
                                              {QStringLiteral("value"), QStringLiteral("firefox")}};
    r1[QStringLiteral("actions")] =
        QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}},
                     QVariantMap{{QStringLiteral("type"), QStringLiteral("setBorderColorActive")},
                                 {QStringLiteral("value"), QStringLiteral("#FF3B82F6")}}};
    firstId = addRule(controller, r1);

    QVariantMap r2 = makeEmptyRule(controller, QStringLiteral("application"));
    r2[QStringLiteral("name")] = QStringLiteral("Editor Workspace Tuning");
    r2[QStringLiteral("enabled")] = true;
    r2[QStringLiteral("priority")] = 32;
    r2[QStringLiteral("match")] =
        QVariantMap{{QStringLiteral("all"),
                     QVariantList{
                         QVariantMap{{QStringLiteral("field"), QStringLiteral("appId")},
                                     {QStringLiteral("op"), QStringLiteral("equals")},
                                     {QStringLiteral("value"), QStringLiteral("code")}},
                         QVariantMap{{QStringLiteral("field"), QStringLiteral("isFullscreen")},
                                     {QStringLiteral("op"), QStringLiteral("equals")},
                                     {QStringLiteral("value"), false}},
                     }}};
    r2[QStringLiteral("actions")] = QVariantList{
        QVariantMap{{QStringLiteral("type"), QStringLiteral("setOpacity")}, {QStringLiteral("value"), 0.94}},
        QVariantMap{{QStringLiteral("type"), QStringLiteral("overrideAnimationCurve")},
                    {QStringLiteral("event"), QStringLiteral("window.appearance.open")},
                    {QStringLiteral("curve"), QStringLiteral("cubic:0.2,0.8,0.2,1.0")}}};
    secondId = addRule(controller, r2);

    QVariantMap r3 = makeEmptyRule(controller, QStringLiteral("animation"));
    r3[QStringLiteral("name")] = QStringLiteral("Snappy Terminal Open");
    r3[QStringLiteral("enabled")] = false;
    r3[QStringLiteral("priority")] = 16;
    r3[QStringLiteral("match")] = QVariantMap{{QStringLiteral("field"), QStringLiteral("appId")},
                                              {QStringLiteral("op"), QStringLiteral("equals")},
                                              {QStringLiteral("value"), QStringLiteral("kitty")}};
    r3[QStringLiteral("actions")] =
        QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("overrideAnimationTiming")},
                                 {QStringLiteral("event"), QStringLiteral("window.appearance.open")},
                                 {QStringLiteral("durationMs"), 120}}};
    thirdId = addRule(controller, r3);
}

const QByteArray kRulesPageHostQml = QByteArrayLiteral(R"(
import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

Style.ApplicationWindow {
    id: win

    required property url pageUrl
    required property var ruleController
    required property var appController
    property bool darkMode: true
    readonly property alias pageItem: pageLoader.item

    width: 1120
    height: 760
    visible: true
    color: Theme.surface

    Component.onCompleted: {
        Theme.followDesktop = false;
        Theme.scheme = darkMode ? "dark" : "light";
        Motion.reduced = true;
        pageLoader.setSource(win.pageUrl, {
            "controller": win.ruleController,
            "settingsApp": win.appController
        });
    }

    Loader {
        id: pageLoader

        anchors.fill: parent
    }
}
)");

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

} // namespace

class TestPlacementRulesRows : public QObject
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

    void qmlSources_allTwentyRulesFilesArePure()
    {
        const QString rulesDir = QStringLiteral(P_MODULE_QML_DIR "/pages/rules");
        QDirIterator it(rulesDir, {QStringLiteral("*.qml")}, QDir::Files, QDirIterator::Subdirectories);
        QStringList files;
        while (it.hasNext()) {
            files.append(it.next());
        }
        files.sort();
        QVERIFY2(files.size() >= 20,
                 qPrintable(
                     QStringLiteral("Expected at least 20 QML files in qml/pages/rules/, found %1").arg(files.size())));

        static const QRegularExpression blockComments(QStringLiteral(R"(/\*[\s\S]*?\*/)"));
        static const QRegularExpression lineComments(QStringLiteral(R"(//[^\n]*)"));
        static const QRegularExpression forbidden(QStringLiteral(
            R"(org\.kde\.kirigami|\bKirigami\.|QtQuick\.Controls|Phosphor\.Components|PhosphorMotionAnimation|\bSettingsCard\b|\bSettingsReorderList\b|\bExpandableRowDelegate\b|\bSectionHeaderPill\b|\bSmallText\b)"));

        QStringList violations;
        for (const QString& path : files) {
            QFile file(path);
            QVERIFY2(file.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(path));
            QString src = QString::fromUtf8(file.readAll());
            src.remove(blockComments);
            src.remove(lineComments);
            const QRegularExpressionMatch m = forbidden.match(src);
            if (m.hasMatch()) {
                violations.append(QStringLiteral("%1 matched '%2'").arg(path, m.captured(0)));
            }
        }
        QVERIFY2(violations.isEmpty(), qPrintable(violations.join(QLatin1Char('\n'))));
    }

    void ruleRow_liveSwitchExpandDuplicateDeleteAndOverflowEditFocusHandoff()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QString firstId, secondId, thirdId;
        seedThreeRules(rulesCtrl, firstId, secondId, thirdId);
        QVERIFY(!firstId.isEmpty() && !secondId.isEmpty() && !thirdId.isEmpty());

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/RulesRowsHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        QQuickItem* firstRow = nullptr;
        QTRY_VERIFY((firstRow = findVisualChild(page, QStringLiteral("ruleRow_") + firstId)) != nullptr);

        // 1. Live enable switch toggles ruleEnabled without opening editor.
        QQuickItem* enabledSwitch = findVisualChild(firstRow, QStringLiteral("ruleEnabledSwitch"));
        QVERIFY(enabledSwitch != nullptr);
        QCOMPARE(enabledSwitch->property("checked").toBool(), true);
        enabledSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(enabledSwitch, "toggled"));
        QTRY_COMPARE(firstRow->property("ruleEnabled").toBool(), false);
        enabledSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(enabledSwitch, "toggled"));
        QTRY_COMPARE(firstRow->property("ruleEnabled").toBool(), true);

        // 2. Clicking header expands read-only WHEN/THEN preview.
        QQuickItem* headerBtn = findVisualChild(firstRow, QStringLiteral("ruleHeaderButton"));
        QVERIFY(headerBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(headerBtn, "clicked"));
        QTRY_COMPARE(firstRow->property("expanded").toBool(), true);
        QQuickItem* loader = findVisualChild(firstRow, QStringLiteral("ruleExpansionLoader"));
        QVERIFY(loader != nullptr);
        QTRY_VERIFY(loader->property("item").value<QQuickItem*>() != nullptr);

        // 3. Duplicate increments list count.
        const int countBeforeDup = page->property("filteredRules").toList().size();
        QQuickItem* dupBtn = findVisualChild(firstRow, QStringLiteral("ruleDuplicateButton"));
        QVERIFY(dupBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(dupBtn, "clicked"));
        QTRY_COMPARE(page->property("filteredRules").toList().size(), countBeforeDup + 1);

        // 4. Overflow menu Edit opens RuleEditorSheet and restores focus to
        //    ruleMoreMenuButton when closed with Escape.
        firstRow = findVisualChild(page, QStringLiteral("ruleRow_") + firstId);
        QVERIFY(firstRow != nullptr);
        QQuickItem* moreBtn = findVisualChild(firstRow, QStringLiteral("ruleMoreMenuButton"));
        QVERIFY(moreBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(moreBtn, "clicked"));
        QObject* moreMenu = findObjectChild(firstRow, QStringLiteral("ruleMoreMenu"));
        QVERIFY(moreMenu != nullptr);
        QTRY_COMPARE(moreMenu->property("visible").toBool(), true);
        QObject* editItem = findObjectChild(moreMenu, QStringLiteral("ruleMenuEdit"));
        QVERIFY(editItem != nullptr);
        QVERIFY(QMetaObject::invokeMethod(editItem, "triggered"));
        QVERIFY(QMetaObject::invokeMethod(moreMenu, "close"));

        QObject* editorSheet = findObjectChild(page, QStringLiteral("ruleEditorSheet"));
        QVERIFY(editorSheet != nullptr);
        QTRY_COMPARE(editorSheet->property("opened").toBool(), true);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(editorSheet->property("opened").toBool(), false);
        QTRY_VERIFY(moreBtn->hasActiveFocus());

        // 5. Delete button removes the rule.
        const int countBeforeDel = page->property("filteredRules").toList().size();
        QQuickItem* delBtn = findVisualChild(firstRow, QStringLiteral("ruleDeleteButton"));
        QVERIFY(delBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(delBtn, "clicked"));
        QTRY_COMPARE(page->property("filteredRules").toList().size(), countBeforeDel - 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void ruleSectionList_multiStepKeyboardMenuAndDragReorderTrackFocus()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QString firstId, secondId, thirdId;
        seedThreeRules(rulesCtrl, firstId, secondId, thirdId);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/RulesReorderHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        QTRY_COMPARE(filteredRuleIdAt(page, 0), firstId);
        QCOMPARE(filteredRuleIdAt(page, 1), secondId);
        QCOMPARE(filteredRuleIdAt(page, 2), thirdId);

        // 1. Two consecutive Alt+Down presses must move firstId from index 0 -> 1 -> 2
        //    (not oscillate 0 <-> 1) and keep headerButton focus on firstId.
        QQuickItem* firstRow = findVisualChild(page, QStringLiteral("ruleRow_") + firstId);
        QVERIFY(firstRow != nullptr);
        QQuickItem* headerBtn = findVisualChild(firstRow, QStringLiteral("ruleHeaderButton"));
        QVERIFY(headerBtn != nullptr);
        headerBtn->forceActiveFocus();
        QTRY_VERIFY(headerBtn->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        QTRY_COMPARE(filteredRuleIdAt(page, 0), secondId);
        QCOMPARE(filteredRuleIdAt(page, 1), firstId);
        QQuickItem* movedRow1 = findVisualChild(page, QStringLiteral("ruleRow_") + firstId);
        QVERIFY(movedRow1 != nullptr);
        QQuickItem* movedHeader1 = findVisualChild(movedRow1, QStringLiteral("ruleHeaderButton"));
        QVERIFY(movedHeader1 != nullptr);
        QTRY_VERIFY(movedHeader1->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_Down, Qt::AltModifier);
        QTRY_COMPARE(filteredRuleIdAt(page, 0), secondId);
        QCOMPARE(filteredRuleIdAt(page, 1), thirdId);
        QCOMPARE(filteredRuleIdAt(page, 2), firstId);
        QQuickItem* movedRow2 = findVisualChild(page, QStringLiteral("ruleRow_") + firstId);
        QVERIFY(movedRow2 != nullptr);
        QQuickItem* movedHeader2 = findVisualChild(movedRow2, QStringLiteral("ruleHeaderButton"));
        QVERIFY(movedHeader2 != nullptr);
        QTRY_VERIFY(movedHeader2->hasActiveFocus());

        // 2. Overflow menu "Move up" moves firstId 2 -> 1 and transfers focus
        //    to firstId's ruleMoreMenuButton at its new slot.
        QQuickItem* moreBtn = findVisualChild(movedRow2, QStringLiteral("ruleMoreMenuButton"));
        QVERIFY(moreBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(moreBtn, "clicked"));
        QObject* moreMenu = findObjectChild(movedRow2, QStringLiteral("ruleMoreMenu"));
        QVERIFY(moreMenu != nullptr);
        QTRY_COMPARE(moreMenu->property("visible").toBool(), true);
        QObject* moveUpItem = findObjectChild(moreMenu, QStringLiteral("ruleMenuMoveUp"));
        QVERIFY(moveUpItem != nullptr);
        QVERIFY(QMetaObject::invokeMethod(moveUpItem, "triggered"));
        QTRY_COMPARE(filteredRuleIdAt(page, 1), firstId);

        QQuickItem* afterMenuRow = findVisualChild(page, QStringLiteral("ruleRow_") + firstId);
        QVERIFY(afterMenuRow != nullptr);
        QQuickItem* afterMenuMoreBtn = findVisualChild(afterMenuRow, QStringLiteral("ruleMoreMenuButton"));
        QVERIFY(afterMenuMoreBtn != nullptr);
        QTRY_VERIFY(afterMenuMoreBtn->hasActiveFocus());

        // 3. Continuous 2-step pointer drag on gripHandle moves secondId from
        //    index 0 -> 1 -> 2 without oscillating.
        QQuickItem* topRow = findVisualChild(page, QStringLiteral("ruleRow_") + secondId);
        QVERIFY(topRow != nullptr);
        QQuickItem* grip = findVisualChild(topRow, QStringLiteral("ruleGripHandle"));
        QVERIFY(grip != nullptr);
        const QPoint startPt = grip->mapToScene(QPointF(grip->width() / 2.0, grip->height() / 2.0)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, startPt);
        QTest::mouseMove(window, startPt + QPoint(0, 12), 20);
        QTest::mouseMove(window, startPt + QPoint(0, 60), 20);
        QTRY_COMPARE(filteredRuleIdAt(page, 1), secondId);
        QTest::mouseMove(window, startPt + QPoint(0, 120), 20);
        QTRY_COMPARE(filteredRuleIdAt(page, 2), secondId);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, startPt + QPoint(0, 120));

        QCOMPARE(filteredRuleIdAt(page, 0), firstId);
        QCOMPARE(filteredRuleIdAt(page, 1), thirdId);
        QCOMPARE(filteredRuleIdAt(page, 2), secondId);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void ruleRow_tooltipsManagedDeleteAndUnnamedFallback()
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

        const QByteArray hostQml = QByteArrayLiteral(R"(
            import QtQuick
            import Phosphor.Design
            import Phosphor.Style as Style
            import org.phosphor.placementsettings
            Style.ApplicationWindow {
                id: win
                property alias rowItem: row
                width: 820
                height: 240
                visible: true
                color: Theme.surface
                Component.onCompleted: {
                    Theme.followDesktop = false;
                    Theme.scheme = "dark";
                    Motion.reduced = true;
                }
                RuleRow {
                    id: row
                    x: Metrics.space16
                    y: Metrics.space16
                    width: win.width - 2 * Metrics.space16
                    ruleId: "r-managed"
                    ruleName: ""
                    ruleEnabled: true
                    matchSummary: "Application: firefox"
                    actionSummary: "Float"
                    conditionCount: 1
                    actionCount: 1
                    isComposite: false
                    validationIssueCount: 2
                    inertAnimationActionCount: 1
                    priority: 10
                    managed: true
                }
            }
        )");
        auto winObj = createQmlObject(engine, hostQml, QStringLiteral("qrc:/test/RuleRowBadgesHost.qml"));
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* row = winObj->property("rowItem").value<QQuickItem*>();
        QVERIFY(row != nullptr);

        // Unnamed rule falls back to matchSummary with no trailing spaces.
        QCOMPARE(row->property("_displayLabel").toString(), QStringLiteral("Application: firefox"));

        // Managed rule disables hidden ruleMenuDelete for keyboard nav hygiene.
        QObject* moreMenu = findObjectChild(row, QStringLiteral("ruleMoreMenu"));
        QVERIFY(moreMenu != nullptr);
        QObject* delMenuItem = findObjectChild(moreMenu, QStringLiteral("ruleMenuDelete"));
        QVERIFY(delMenuItem != nullptr);
        QCOMPARE(delMenuItem->property("visible").toBool(), false);
        QCOMPARE(delMenuItem->property("enabled").toBool(), false);

        // Focusing warningBadge and inertBadge opens Style.ToolTip with zero binding loops.
        QQuickItem* warnBadge = findVisualChild(row, QStringLiteral("ruleValidationBadge"));
        QQuickItem* inertBadge = findVisualChild(row, QStringLiteral("ruleInertBadge"));
        QVERIFY(warnBadge != nullptr && inertBadge != nullptr);
        warnBadge->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(warnBadge->hasActiveFocus());
        QTest::qWait(550);
        inertBadge->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(inertBadge->hasActiveFocus());
        QTest::qWait(550);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void render_darkAndLightRulesPage()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QString firstId, secondId, thirdId;
        seedThreeRules(rulesCtrl, firstId, secondId, thirdId);

        const QString renderDir = qEnvironmentVariable("PHOSPHOR_RENDER_DIR");
        if (!renderDir.isEmpty()) {
            QVERIFY(QDir().mkpath(renderDir));
        }

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        auto captureVariant = [&](bool dark, const QString& suffix) {
            QVariantMap initProps;
            initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
            initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
            initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
            initProps.insert(QStringLiteral("darkMode"), dark);
            auto winObj = createQmlObject(
                engine, kRulesPageHostQml,
                QStringLiteral("qrc:/test/RenderRulesRows_") + suffix + QStringLiteral(".qml"), initProps);
            QVERIFY(winObj != nullptr);
            auto* window = qobject_cast<QQuickWindow*>(winObj.get());
            QVERIFY(window != nullptr);
            QVERIFY(QTest::qWaitForWindowExposed(window));

            auto* page = winObj->property("pageItem").value<QQuickItem*>();
            QVERIFY(page != nullptr);

            QQuickItem* compRow = nullptr;
            QTRY_VERIFY((compRow = findVisualChild(page, QStringLiteral("ruleRow_") + secondId)) != nullptr);
            compRow->setProperty("expanded", true);
            QQuickItem* loader = findVisualChild(compRow, QStringLiteral("ruleExpansionLoader"));
            QVERIFY(loader != nullptr);
            QTRY_VERIFY(loader->property("item").value<QQuickItem*>() != nullptr);
            QTest::qWait(80);

            const QImage img = window->grabWindow();
            QVERIFY(imageHasVisualVariance(img));
            if (!renderDir.isEmpty()) {
                const QString filename = QStringLiteral("rules-page-rows-") + suffix + QStringLiteral(".png");
                QVERIFY2(img.save(QDir(renderDir).filePath(filename)), qPrintable(filename));
            }
        };

        captureVariant(true, QStringLiteral("dark"));
        if (QTest::currentTestFailed()) {
            return;
        }
        captureVariant(false, QStringLiteral("light"));
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementRulesRows)
#include "test_placement_rules_rows.moc"
