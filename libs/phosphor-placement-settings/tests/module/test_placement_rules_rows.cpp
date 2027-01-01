// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end verification for the split-view Rules page, RuleListPane,
// RuleDetailPane, RuleRow, RuleSectionList, RuleVocabularyPicker, and
// AddRuleWizard (Phosphor.Design + Phosphor.Settings + Phosphor.Style only,
// zero Kirigami, zero QtQuick.Controls, zero QtQuick.Dialogs, zero
// Phosphor.Components, zero PhosphorMotionAnimation):
//   * Static purity across ALL .qml files in qml/pages/rules/
//   * Selecting a rule opens it in the detail pane without dirtying RuleController
//   * Live inline editing stages changes, validates live, blocks Apply on
//     invalid drafts, and supports Discard & Apply
//   * Built-in (managed) rules open read-only with a badge + Duplicate creates
//     an editable user copy and selects it
//   * Narrow-width (< 760 px) switches between list and detail with Back button
//   * Searchable two-column grouped condition & action pickers expose every
//     field/action and filter by search query
//   * New rule wizard creates and selects the new rule in the detail pane
//   * Delete confirmation flow (Cancel keeps, Delete removes)
//   * RuleSectionList multi-step Alt+Down keyboard, menu, and drag reorder
//   * Offscreen software renders (PHOSPHOR_RENDER_DIR):
//       rules-split-dark.png, rules-split-light.png,
//       rules-picker-dark.png, rules-narrow-dark.png

#include "helpers/ModuleHarness.h"
#include "qmlsource.h"

#include <PhosphorControl/PageController.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <limits>
#include <memory>
#include <string_view>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

QQuickItem* findVisualText(QQuickItem* root, const QString& text)
{
    if (root == nullptr) {
        return nullptr;
    }
    if (root->inherits("QQuickText") && root->property("text").toString() == text) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findVisualText(child, text)) {
            return found;
        }
    }
    return nullptr;
}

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

void collectObjectsInSubtree(QObject* root, const QString& objectName, QSet<QObject*>& visited, QList<QObject*>& out)
{
    if (root == nullptr || visited.contains(root)) {
        return;
    }
    visited.insert(root);
    if (root->objectName() == objectName) {
        out.append(root);
    }
    for (QObject* child : root->children()) {
        collectObjectsInSubtree(child, objectName, visited, out);
    }
    if (auto* item = qobject_cast<QQuickItem*>(root)) {
        for (QQuickItem* child : item->childItems()) {
            collectObjectsInSubtree(child, objectName, visited, out);
        }
    }
}

QObject* findObjectChild(QObject* root, const QString& objectName)
{
    QSet<QObject*> visited;
    QList<QObject*> found;
    collectObjectsInSubtree(root, objectName, visited, found);
    return found.isEmpty() ? nullptr : found.first();
}

QObject* findOpenedObjectChild(QObject* root, const QString& objectName)
{
    QSet<QObject*> visited;
    QList<QObject*> all;
    collectObjectsInSubtree(root, objectName, visited, all);
    for (QObject* obj : all) {
        if (obj->property("opened").toBool()) {
            return obj;
        }
    }
    return nullptr;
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

const QString kSeedRule1Id = QStringLiteral("{10000000-0000-0000-0000-000000000001}");
const QString kSeedRule2Id = QStringLiteral("{10000000-0000-0000-0000-000000000002}");
const QString kSeedRule3Id = QStringLiteral("{10000000-0000-0000-0000-000000000003}");
const QString kSeedManagedId = QStringLiteral("{10000000-0000-0000-0000-000000000004}");

void writeSampleRulesFile(const QString& configPath, bool includeManaged = true)
{
    const QDir dir = QFileInfo(configPath).dir();
    QDir().mkpath(dir.absolutePath());

    const QJsonObject r1{
        {QStringLiteral("id"), kSeedRule1Id},
        {QStringLiteral("name"), QStringLiteral("Steam friends")},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("priority"), 48},
        {QStringLiteral("match"),
         QJsonObject{{QStringLiteral("all"),
                      QJsonArray{
                          QJsonObject{{QStringLiteral("field"), QStringLiteral("appId")},
                                      {QStringLiteral("op"), QStringLiteral("equals")},
                                      {QStringLiteral("value"), QStringLiteral("steam")}},
                          QJsonObject{{QStringLiteral("any"),
                                       QJsonArray{
                                           QJsonObject{{QStringLiteral("field"), QStringLiteral("title")},
                                                       {QStringLiteral("op"), QStringLiteral("contains")},
                                                       {QStringLiteral("value"), QStringLiteral("Friends List")}},
                                           QJsonObject{{QStringLiteral("field"), QStringLiteral("windowType")},
                                                       {QStringLiteral("op"), QStringLiteral("equals")},
                                                       {QStringLiteral("value"), 3}},
                                       }}},
                      }}}},
        {QStringLiteral("actions"),
         QJsonArray{
             QJsonObject{{QStringLiteral("type"), QStringLiteral("float")}},
             QJsonObject{{QStringLiteral("type"), QStringLiteral("setBorderColorActive")},
                         {QStringLiteral("value"), QStringLiteral("#FF7C5CFF")}},
         }},
    };

    const QJsonObject r2{
        {QStringLiteral("id"), kSeedRule2Id},
        {QStringLiteral("name"), QStringLiteral("Terminals")},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("priority"), 32},
        {QStringLiteral("match"),
         QJsonObject{{QStringLiteral("field"), QStringLiteral("appId")},
                     {QStringLiteral("op"), QStringLiteral("equals")},
                     {QStringLiteral("value"), QStringLiteral("org.kde.konsole")}}},
        {QStringLiteral("actions"),
         QJsonArray{
             QJsonObject{{QStringLiteral("type"), QStringLiteral("setOpacity")}, {QStringLiteral("value"), 0.94}},
         }},
    };

    const QJsonObject r3{
        {QStringLiteral("id"), kSeedRule3Id},
        {QStringLiteral("name"), QStringLiteral("Video calls")},
        {QStringLiteral("enabled"), false},
        {QStringLiteral("priority"), 16},
        {QStringLiteral("match"),
         QJsonObject{{QStringLiteral("field"), QStringLiteral("appId")},
                     {QStringLiteral("op"), QStringLiteral("equals")},
                     {QStringLiteral("value"), QStringLiteral("zoom")}}},
        {QStringLiteral("actions"),
         QJsonArray{
             QJsonObject{{QStringLiteral("type"), QStringLiteral("float")}},
         }},
    };

    QJsonArray rules{r1, r2, r3};
    if (includeManaged) {
        const QJsonObject managed{
            {QStringLiteral("id"), kSeedManagedId},
            {QStringLiteral("name"), QStringLiteral("Picture in picture")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("managed"), true},
            {QStringLiteral("priority"), std::numeric_limits<int>::min()},
            {QStringLiteral("match"),
             QJsonObject{{QStringLiteral("field"), QStringLiteral("title")},
                         {QStringLiteral("op"), QStringLiteral("contains")},
                         {QStringLiteral("value"), QStringLiteral("Picture-in-Picture")}}},
            {QStringLiteral("actions"),
             QJsonArray{
                 QJsonObject{{QStringLiteral("type"), QStringLiteral("float")}},
             }},
        };
        rules.append(managed);
    }

    const QJsonObject root{{QStringLiteral("_version"), 4}, {QStringLiteral("rules"), rules}};
    QFile f(dir.filePath(QStringLiteral("rules.json")));
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    f.close();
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
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

Style.ApplicationWindow {
    id: win

    required property url pageUrl
    required property var ruleController
    required property var appController
    property bool darkMode: true
    property int hostWidth: 1100
    property int hostHeight: 760
    readonly property alias pageItem: pageLoader.item
    readonly property Item overlayItem: T.Overlay.overlay

    width: hostWidth
    height: hostHeight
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

    void qmlSources_allRulesFilesArePure()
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
            R"(org\.kde\.kirigami|\bKirigami\.|QtQuick\.Controls|QtQuick\.Dialogs|Phosphor\.Components|PhosphorMotionAnimation|\bSettingsCard\b|\bSettingsReorderList\b|\bExpandableRowDelegate\b|\bSectionHeaderPill\b|\bSmallText\b)"));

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

    /// Selecting rules in the split-view list opens them in the detail pane
    /// without ever marking RuleController dirty.
    void splitView_selectingRuleDoesNotDirtyController()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, true);
        });
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);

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
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SplitSelectHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // First rule auto-selected, controller remains clean.
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule1Id);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);

        // Click second rule row -> detail pane switches, controller remains clean.
        QQuickItem* row2 = nullptr;
        QTRY_VERIFY((row2 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule2Id)) != nullptr);
        QQuickItem* hdr2 = findVisualChild(row2, QStringLiteral("ruleHeaderButton"));
        QVERIFY(hdr2 != nullptr);
        QVERIFY(QMetaObject::invokeMethod(hdr2, "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);

        QQuickItem* title = findVisualChild(page, QStringLiteral("detailRuleTitle"));
        QVERIFY(title != nullptr);
        QTRY_COMPARE(title->property("text").toString(), QStringLiteral("Terminals"));
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);

        // Click built-in rule row -> detail pane shows read-only, still clean.
        QQuickItem* managedRow = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedManagedId);
        QVERIFY(managedRow != nullptr);
        QQuickItem* hdrManaged = findVisualChild(managedRow, QStringLiteral("ruleHeaderButton"));
        QVERIFY(hdrManaged != nullptr);
        QVERIFY(QMetaObject::invokeMethod(hdrManaged, "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedManagedId);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// Inline edits stage live into RuleController, validate live (blocking
    /// Apply on invalid drafts), and support Discard and Apply cleanly.
    void splitView_inlineEditStagesDiscardApplyAndValidatesLive()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(static_cast<QObject*>(rulesCtrl)));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SplitEditHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Select rule 2 ("Terminals") for simple leaf edit.
        QQuickItem* row2 = nullptr;
        QTRY_VERIFY((row2 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule2Id)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row2, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);

        // 1. Live name edit stages immediately into RuleController & list row.
        QQuickItem* nameField = nullptr;
        QTRY_VERIFY((nameField = findVisualChild(page, QStringLiteral("ruleNameField"))) != nullptr);
        nameField->setProperty("text", QStringLiteral("My Terminals"));
        QVERIFY(QMetaObject::invokeMethod(nameField, "textEdited"));
        QTRY_COMPARE(rulesCtrl->property("dirty").toBool(), true);
        QTRY_COMPARE(findVisualChild(page, QStringLiteral("detailRuleTitle"))->property("text").toString(),
                     QStringLiteral("My Terminals"));

        // 2. Discard reverts the staged edit and refreshes the detail pane.
        rulesCtrl->discard();
        QTRY_COMPARE(rulesCtrl->property("dirty").toBool(), false);
        QTRY_COMPARE(findVisualChild(page, QStringLiteral("detailRuleTitle"))->property("text").toString(),
                     QStringLiteral("Terminals"));
        QTRY_COMPARE(nameField->property("text").toString(), QStringLiteral("Terminals"));

        // 3. Clearing the match value makes the inline draft invalid and blocks Apply.
        QQuickItem* valueField = nullptr;
        QTRY_VERIFY((valueField = findVisualChild(page, QStringLiteral("matchStringValueField"))) != nullptr);
        valueField->setProperty("text", QString());
        QVERIFY(QMetaObject::invokeMethod(valueField, "textEdited"));
        QTRY_COMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), true);

        QSignalSpy applySpy(rulesCtrl, SIGNAL(applyResult(bool, QString)));
        QVERIFY(applySpy.isValid());
        rulesCtrl->apply();
        QTRY_COMPARE(applySpy.count(), 1);
        QCOMPARE(applySpy.last().at(0).toBool(), false);
        QVERIFY(!applySpy.last().at(1).toString().isEmpty());

        // 4. Fixing the value clears the invalid draft and Apply succeeds.
        valueField->setProperty("text", QStringLiteral("alacritty"));
        QVERIFY(QMetaObject::invokeMethod(valueField, "textEdited"));
        QTRY_COMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), false);

        applySpy.clear();
        rulesCtrl->apply();
        QTRY_COMPARE(applySpy.count(), 1);
        QCOMPARE(applySpy.last().at(0).toBool(), true);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);

        QVariantMap persisted;
        QVERIFY(QMetaObject::invokeMethod(rulesCtrl, "ruleJson", Q_RETURN_ARG(QVariantMap, persisted),
                                          Q_ARG(QString, kSeedRule2Id)));
        QCOMPARE(persisted.value(QStringLiteral("match")).toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("alacritty"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// Built-in (managed) rules open read-only with a badge and Duplicate button
    /// that creates an editable user copy and selects it.
    void splitView_builtInRuleIsReadOnlyAndDuplicateCreatesEditableCopy()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, true);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SplitBuiltInHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Included heading appears above managed section.
        QTRY_VERIFY(findVisualChild(page, QStringLiteral("includedRulesHeading")) != nullptr);

        // Select the managed built-in rule.
        QQuickItem* managedRow = nullptr;
        QTRY_VERIFY((managedRow = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedManagedId)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(managedRow, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedManagedId);

        // Read-only badge + notice + read-only views visible; delete hidden; inline editor inactive.
        QQuickItem* badge = findVisualChild(page, QStringLiteral("detailReadOnlyBadge"));
        QQuickItem* notice = findVisualChild(page, QStringLiteral("builtInRuleNotice"));
        QQuickItem* delBtn = findVisualChild(page, QStringLiteral("detailDeleteButton"));
        QVERIFY(badge != nullptr && badge->isVisible());
        QVERIFY(notice != nullptr && notice->isVisible());
        QVERIFY(delBtn != nullptr && !delBtn->isVisible());
        QTRY_VERIFY(findVisualChild(page, QStringLiteral("builtInMatchView")) != nullptr);
        QTRY_VERIFY(findVisualChild(page, QStringLiteral("builtInActionsView")) != nullptr);
        QVERIFY(findVisualChild(page, QStringLiteral("inlineRuleEditorBody")) == nullptr);

        // Clicking Duplicate creates an editable user copy and selects it.
        const int countBefore = page->property("filteredRules").toList().size();
        QQuickItem* dupBtn = findVisualChild(page, QStringLiteral("detailDuplicateButton"));
        QVERIFY(dupBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(dupBtn, "clicked"));

        QTRY_COMPARE(page->property("filteredRules").toList().size(), countBefore + 1);
        const QString newId = page->property("selectedRuleId").toString();
        QVERIFY(!newId.isEmpty() && newId != kSeedManagedId);
        QTRY_VERIFY(findVisualChild(page, QStringLiteral("inlineRuleEditorBody")) != nullptr);
        QVERIFY(!badge->isVisible());
        QVERIFY(delBtn->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// Narrow width (< 760 px) switches cleanly between list and detail panes
    /// with a Back button in the detail header.
    void splitView_narrowModeSwitchesBetweenListAndDetailWithBackButton()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        initProps.insert(QStringLiteral("hostWidth"), 620);
        initProps.insert(QStringLiteral("hostHeight"), 760);
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SplitNarrowHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        QCOMPARE(page->property("narrowLayout").toBool(), true);
        QCOMPARE(page->property("showingDetailInNarrow").toBool(), false);
        QQuickItem* listPane = findVisualChild(page, QStringLiteral("ruleListPane"));
        QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
        QVERIFY(listPane != nullptr && detailPane != nullptr);
        QVERIFY(listPane->isVisible());
        QVERIFY(!detailPane->isVisible());

        // Clicking a rule switches to detail pane and reveals the Back button.
        QQuickItem* row1 = nullptr;
        QTRY_VERIFY((row1 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule1Id)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row1, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("showingDetailInNarrow").toBool(), true);
        QVERIFY(!listPane->isVisible());
        QVERIFY(detailPane->isVisible());

        QQuickItem* backBtn = findVisualChild(page, QStringLiteral("detailBackButton"));
        QVERIFY(backBtn != nullptr && backBtn->isVisible());

        // Clicking Back returns to the list pane.
        QVERIFY(QMetaObject::invokeMethod(backBtn, "clicked"));
        QTRY_COMPARE(page->property("showingDetailInNarrow").toBool(), false);
        QVERIFY(listPane->isVisible());
        QVERIFY(!detailPane->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// Searchable two-column grouped condition and action pickers expose every
    /// real condition field and action type and filter by search query.
    void splitView_groupedConditionAndActionPickersExposeAllAndFilter()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QVariantList allFields;
        QVariantList allActions;
        QVERIFY(QMetaObject::invokeMethod(rulesCtrl, "matchFields", Q_RETURN_ARG(QVariantList, allFields)));
        QVERIFY(QMetaObject::invokeMethod(rulesCtrl, "actionTypes", Q_RETURN_ARG(QVariantList, allActions)));
        QVERIFY(allFields.size() >= 25);
        QVERIFY(allActions.size() >= 50);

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
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SplitPickerHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);
        QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
        QVERIFY(detailPane != nullptr);

        // 1. Condition picker exposes every matchField and filters live.
        QQuickItem* addCondBtn = nullptr;
        QTRY_VERIFY((addCondBtn = findVisualChild(detailPane, QStringLiteral("addConditionButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(addCondBtn, "clicked"));

        QObject* condPicker = nullptr;
        QTRY_VERIFY((condPicker = findOpenedObjectChild(detailPane, QStringLiteral("addConditionPicker"))) != nullptr);
        QCOMPARE(condPicker->property("filteredCount").toInt(), allFields.size());
        QVERIFY(condPicker->property("filteredGroups").toList().size() >= 5);

        condPicker->setProperty("searchText", QStringLiteral("fullscreen"));
        QTRY_VERIFY(condPicker->property("filteredCount").toInt() >= 1);
        QVERIFY(condPicker->property("filteredCount").toInt() < allFields.size());

        // Pick isFullscreen -> closes picker and adds condition to rule.
        auto* overlay = winObj->property("overlayItem").value<QQuickItem*>();
        QVERIFY(overlay != nullptr);
        QQuickItem* fsItem = nullptr;
        QTRY_VERIFY((fsItem = findVisualChild(overlay, QStringLiteral("vocabPickerItem_isFullscreen"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(fsItem, "clicked"));
        QTRY_COMPARE(condPicker->property("visible").toBool(), false);

        // 2. Action picker exposes every actionType and filters live.
        QQuickItem* addActBtn = nullptr;
        QTRY_VERIFY((addActBtn = findVisualChild(detailPane, QStringLiteral("addActionButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(addActBtn, "clicked"));

        QObject* actPicker = findObjectChild(detailPane, QStringLiteral("addActionPicker"));
        QVERIFY(actPicker != nullptr);
        QTRY_COMPARE(actPicker->property("opened").toBool(), true);
        QCOMPARE(actPicker->property("filteredCount").toInt(), allActions.size());
        QVERIFY(actPicker->property("filteredGroups").toList().size() >= 6);

        actPicker->setProperty("searchText", QStringLiteral("opacity"));
        QTRY_VERIFY(actPicker->property("filteredCount").toInt() >= 1);
        QVERIFY(actPicker->property("filteredCount").toInt() < allActions.size());

        QQuickItem* opacityItem = nullptr;
        QTRY_VERIFY((opacityItem = findVisualChild(overlay, QStringLiteral("vocabPickerItem_setOpacity"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(opacityItem, "clicked"));
        QTRY_COMPARE(actPicker->property("visible").toBool(), false);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// New rule wizard creates a rule and selects it directly in the detail pane.
    void splitView_newRuleWizardCreatesAndSelectsInDetailPane()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SplitWizardHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);
        auto* overlay = winObj->property("overlayItem").value<QQuickItem*>();
        QVERIFY(overlay != nullptr);

        const int countBefore = page->property("filteredRules").toList().size();

        QQuickItem* addBtn = findVisualChild(page, QStringLiteral("addRuleButton"));
        QVERIFY(addBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(addBtn, "clicked"));

        QObject* wizard = findObjectChild(page, QStringLiteral("addRuleWizard"));
        QVERIFY(wizard != nullptr);
        QTRY_COMPARE(wizard->property("opened").toBool(), true);

        QQuickItem* floatTile = nullptr;
        QTRY_VERIFY((floatTile = findVisualChild(overlay, QStringLiteral("ruleStart_floatApp"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(floatTile, "clicked"));
        QQuickItem* nextBtn = findVisualChild(overlay, QStringLiteral("accept"));
        QVERIFY(nextBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(nextBtn, "clicked"));
        QTRY_COMPARE(wizard->property("currentStep").toInt(), 1);

        QQuickItem* wizardCard = findVisualChild(overlay, QStringLiteral("ruleDialogCard"));
        QVERIFY(wizardCard != nullptr);
        QQuickItem* valField = nullptr;
        QTRY_VERIFY((valField = findVisualChild(wizardCard, QStringLiteral("matchStringValueField"))) != nullptr);
        valField->setProperty("text", QStringLiteral("org.gnome.Calculator"));
        QVERIFY(QMetaObject::invokeMethod(valField, "textEdited"));
        QTRY_COMPARE(wizard->property("acceptEnabled").toBool(), true);

        QVERIFY(QMetaObject::invokeMethod(findVisualChild(wizardCard, QStringLiteral("accept")), "clicked"));
        QTRY_COMPARE(wizard->property("visible").toBool(), false);

        QTRY_COMPARE(page->property("filteredRules").toList().size(), countBefore + 1);
        const QString createdId = page->property("selectedRuleId").toString();
        QVERIFY(!createdId.isEmpty() && createdId != kSeedRule1Id && createdId != kSeedRule2Id
                && createdId != kSeedRule3Id);

        QQuickItem* detailTitle = findVisualChild(page, QStringLiteral("detailRuleTitle"));
        QVERIFY(detailTitle != nullptr);
        QTRY_COMPARE(detailTitle->property("text").toString(), QStringLiteral("Float an app"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    /// Delete confirmation dialog protects against accidental deletion.
    void splitView_deleteConfirmationFlow()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SplitDeleteHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        const int initialCount = page->property("filteredRules").toList().size();
        QCOMPARE(initialCount, 3);

        // Click Delete in detail header -> opens confirmation dialog.
        QQuickItem* delBtn = findVisualChild(page, QStringLiteral("detailDeleteButton"));
        QVERIFY(delBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(delBtn, "clicked"));

        QObject* confirm = findObjectChild(page, QStringLiteral("deleteRuleQuestion"));
        QVERIFY(confirm != nullptr);
        QTRY_COMPARE(confirm->property("opened").toBool(), true);

        // Reject keeps rule intact.
        QVERIFY(QMetaObject::invokeMethod(confirm, "close"));
        QTRY_COMPARE(confirm->property("visible").toBool(), false);
        QCOMPARE(page->property("filteredRules").toList().size(), initialCount);

        // Accept deletes rule and selects next available rule.
        QVERIFY(QMetaObject::invokeMethod(delBtn, "clicked"));
        QTRY_COMPARE(confirm->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(confirm, "accepted"));
        QVERIFY(QMetaObject::invokeMethod(confirm, "close"));
        QTRY_COMPARE(page->property("filteredRules").toList().size(), initialCount - 1);
        QVERIFY(page->property("selectedRuleId").toString() != kSeedRule1Id);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void ruleRow_liveSwitchAndOverflowDuplicateDelete()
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

        // 1. Live enable switch toggles ruleEnabled and syncs detail header switch.
        QQuickItem* enabledSwitch = findVisualChild(firstRow, QStringLiteral("ruleEnabledSwitch"));
        QVERIFY(enabledSwitch != nullptr);
        QCOMPARE(enabledSwitch->property("checked").toBool(), true);
        enabledSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(enabledSwitch, "toggled"));
        QTRY_COMPARE(firstRow->property("ruleEnabled").toBool(), false);
        enabledSwitch->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(enabledSwitch, "toggled"));
        QTRY_COMPARE(firstRow->property("ruleEnabled").toBool(), true);

        // 2. Overflow menu Duplicate increments list count and selects the copy.
        const int countBeforeDup = page->property("filteredRules").toList().size();
        QQuickItem* moreBtn = findVisualChild(firstRow, QStringLiteral("ruleMoreMenuButton"));
        QVERIFY(moreBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(moreBtn, "clicked"));
        QObject* moreMenu = findObjectChild(firstRow, QStringLiteral("ruleMoreMenu"));
        QVERIFY(moreMenu != nullptr);
        QTRY_COMPARE(moreMenu->property("visible").toBool(), true);
        QObject* dupItem = findObjectChild(moreMenu, QStringLiteral("ruleMenuDuplicate"));
        QVERIFY(dupItem != nullptr);
        QVERIFY(QMetaObject::invokeMethod(dupItem, "triggered"));
        QVERIFY(QMetaObject::invokeMethod(moreMenu, "close"));
        QTRY_COMPARE(page->property("filteredRules").toList().size(), countBeforeDup + 1);

        // 3. Overflow menu Delete opens confirmation dialog, and accepting deletes it.
        const int countBeforeDel = page->property("filteredRules").toList().size();
        firstRow = findVisualChild(page, QStringLiteral("ruleRow_") + firstId);
        QVERIFY(firstRow != nullptr);
        moreBtn = findVisualChild(firstRow, QStringLiteral("ruleMoreMenuButton"));
        QVERIFY(QMetaObject::invokeMethod(moreBtn, "clicked"));
        moreMenu = findObjectChild(firstRow, QStringLiteral("ruleMoreMenu"));
        QTRY_COMPARE(moreMenu->property("visible").toBool(), true);
        QObject* delItem = findObjectChild(moreMenu, QStringLiteral("ruleMenuDelete"));
        QVERIFY(delItem != nullptr);
        QVERIFY(QMetaObject::invokeMethod(delItem, "triggered"));
        QVERIFY(QMetaObject::invokeMethod(moreMenu, "close"));

        QObject* confirm = findObjectChild(page, QStringLiteral("deleteRuleQuestion"));
        QVERIFY(confirm != nullptr);
        QTRY_COMPARE(confirm->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(confirm, "accepted"));
        QVERIFY(QMetaObject::invokeMethod(confirm, "close"));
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

        // 1. Two consecutive Alt+Down presses move firstId from index 0 -> 1 -> 2
        //    and keep headerButton focus on firstId.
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
        const int step = qCeil(topRow->height()) + 8;
        const QPoint startPt = grip->mapToScene(QPointF(grip->width() / 2.0, grip->height() / 2.0)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, startPt);
        QTest::mouseMove(window, startPt + QPoint(0, 12), 20);
        QTest::mouseMove(window, startPt + QPoint(0, step), 20);
        QTRY_COMPARE(filteredRuleIdAt(page, 1), secondId);
        QTest::mouseMove(window, startPt + QPoint(0, step * 2), 20);
        QTRY_COMPARE(filteredRuleIdAt(page, 2), secondId);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, startPt + QPoint(0, step * 2));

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
                width: 320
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

        // Unnamed rule falls back to matchSummary.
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

    void splitView_sourceFilterReturnsToAllAfterClearFilters()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, true);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj = createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/SourceFilterClearHost.qml"),
                                      initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        QQuickItem* sourceFilter = findVisualChild(page, QStringLiteral("rulesSourceFilter"));
        QVERIFY(sourceFilter != nullptr);
        QCOMPARE(sourceFilter->property("value").toString(), QStringLiteral("all"));
        QCOMPARE(page->property("filteredRules").toList().size(), 4);

        // Click the "Active" option inside Segmented so its internal TapHandler writes `root.value`.
        QQuickItem* activeText = findVisualText(sourceFilter, QStringLiteral("Active"));
        QVERIFY(activeText != nullptr);
        const QPoint activePt =
            activeText->mapToScene(QPointF(activeText->width() / 2.0, activeText->height() / 2.0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, activePt);
        QTRY_COMPARE(page->property("quickFilter").toString(), QStringLiteral("active"));
        QCOMPARE(sourceFilter->property("value").toString(), QStringLiteral("active"));
        QCOMPARE(page->property("filteredRules").toList().size(), 3);

        // Reset via RuleListPane.clearSearchAndFilters(): Segmented must visually return to "all".
        QQuickItem* listPane = findVisualChild(page, QStringLiteral("ruleListPane"));
        QVERIFY(listPane != nullptr);
        QVERIFY(QMetaObject::invokeMethod(listPane, "clearSearchAndFilters"));
        QTRY_COMPARE(page->property("quickFilter").toString(), QStringLiteral("all"));
        QCOMPARE(sourceFilter->property("value").toString(), QStringLiteral("all"));
        QCOMPARE(page->property("filteredRules").toList().size(), 4);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_kindSegmentedUpdatesAcrossCompositeRuleSwitch()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        // Seed two composite rules: rule A starts as `all`, rule B starts as `none`.
        QVariantMap ruleA = makeEmptyRule(rulesCtrl, QStringLiteral("application"));
        ruleA[QStringLiteral("name")] = QStringLiteral("Composite A");
        ruleA[QStringLiteral("priority")] = 48;
        ruleA[QStringLiteral("match")] =
            QVariantMap{{QStringLiteral("all"),
                         QVariantList{QVariantMap{{QStringLiteral("field"), QStringLiteral("appId")},
                                                  {QStringLiteral("op"), QStringLiteral("equals")},
                                                  {QStringLiteral("value"), QStringLiteral("alpha")}},
                                      QVariantMap{{QStringLiteral("field"), QStringLiteral("title")},
                                                  {QStringLiteral("op"), QStringLiteral("contains")},
                                                  {QStringLiteral("value"), QStringLiteral("Main")}}}}};
        ruleA[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
        const QString idA = addRule(rulesCtrl, ruleA);
        QVERIFY(!idA.isEmpty());

        QVariantMap ruleB = makeEmptyRule(rulesCtrl, QStringLiteral("application"));
        ruleB[QStringLiteral("name")] = QStringLiteral("Composite B");
        ruleB[QStringLiteral("priority")] = 32;
        ruleB[QStringLiteral("match")] =
            QVariantMap{{QStringLiteral("none"),
                         QVariantList{QVariantMap{{QStringLiteral("field"), QStringLiteral("appId")},
                                                  {QStringLiteral("op"), QStringLiteral("equals")},
                                                  {QStringLiteral("value"), QStringLiteral("beta")}}}}};
        ruleB[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
        const QString idB = addRule(rulesCtrl, ruleB);
        QVERIFY(!idB.isEmpty());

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
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/KindSegmentedHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Select rule A explicitly ("all").
        QQuickItem* rowA = nullptr;
        QTRY_VERIFY((rowA = findVisualChild(page, QStringLiteral("ruleRow_") + idA)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(rowA, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), idA);

        QQuickItem* kindSeg = nullptr;
        QTRY_VERIFY((kindSeg = findVisualChild(page, QStringLiteral("matchGroupKindSegmented"))) != nullptr);
        QCOMPARE(kindSeg->property("value").toString(), QStringLiteral("all"));

        // Click "Any" in Segmented on rule A (imperatively writes `root.value = "any"`).
        QQuickItem* anyText = findVisualText(kindSeg, QStringLiteral("Any"));
        QVERIFY(anyText != nullptr);
        const QPoint anyPt = anyText->mapToScene(QPointF(anyText->width() / 2.0, anyText->height() / 2.0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, anyPt);
        QTRY_COMPARE(kindSeg->property("value").toString(), QStringLiteral("any"));

        // Switch to composite rule B ("none"): kindSegmented must visually update to "none".
        QQuickItem* rowB = findVisualChild(page, QStringLiteral("ruleRow_") + idB);
        QVERIFY(rowB != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(rowB, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), idB);
        QTRY_COMPARE(kindSeg->property("value").toString(), QStringLiteral("none"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_vocabularyButtonUpdatesHighlightOnRuleSwitchAfterPick()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj =
            createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/VocabHighlightHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Select rule 2 (leaf appId == "org.kde.konsole").
        QQuickItem* row2 = nullptr;
        QTRY_VERIFY((row2 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule2Id)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row2, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);

        QQuickItem* fieldCombo = nullptr;
        QTRY_VERIFY((fieldCombo = findVisualChild(page, QStringLiteral("matchFieldCombo"))) != nullptr);
        const int appIdIdx = fieldCombo->property("currentIndex").toInt();
        QVERIFY(appIdIdx >= 0);

        // Open its vocabulary popup and pick "title".
        QVERIFY(QMetaObject::invokeMethod(fieldCombo, "clicked"));
        QObject* popup = fieldCombo->property("popup").value<QObject*>();
        QVERIFY(popup != nullptr);
        QTRY_COMPARE(popup->property("opened").toBool(), true);
        QObject* titleItem = findObjectChild(popup, QStringLiteral("vocabPickerItem_title"));
        QVERIFY(titleItem != nullptr);
        QVERIFY(QMetaObject::invokeMethod(titleItem, "clicked"));
        QTRY_COMPARE(popup->property("visible").toBool(), false);
        QTRY_COMPARE(popup->property("selectedId").toString(), QStringLiteral("title"));
        const int titleIdx = fieldCombo->property("currentIndex").toInt();
        QVERIFY(titleIdx >= 0 && titleIdx != appIdIdx);

        // Fill the newly seeded title value so rule 2 is valid before switching.
        QQuickItem* valField = findVisualChild(page, QStringLiteral("matchStringValueField"));
        QVERIFY(valField != nullptr);
        valField->setProperty("text", QStringLiteral("Konsole"));
        QVERIFY(QMetaObject::invokeMethod(valField, "textEdited"));
        QTRY_COMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), false);

        // Switch to rule 3 (leaf appId == "zoom"): currentIndex & popup.selectedId must follow back to appId.
        QQuickItem* row3 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule3Id);
        QVERIFY(row3 != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row3, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule3Id);
        QTRY_COMPARE(fieldCombo->property("currentIndex").toInt(), appIdIdx);
        QCOMPARE(popup->property("selectedId").toString(), QStringLiteral("appId"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_listSwitchTogglePreservesInvalidDraft()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj = createQmlObject(engine, kRulesPageHostQml, QStringLiteral("qrc:/test/ToggleInvalidDraftHost.qml"),
                                      initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Select rule 2 ("Terminals", enabled = true).
        QQuickItem* row2 = nullptr;
        QTRY_VERIFY((row2 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule2Id)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row2, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);

        QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
        QVERIFY(detailPane != nullptr);

        // Make the inline draft invalid by clearing its match value.
        QQuickItem* valueField = nullptr;
        QTRY_VERIFY((valueField = findVisualChild(page, QStringLiteral("matchStringValueField"))) != nullptr);
        valueField->setProperty("text", QString());
        QVERIFY(QMetaObject::invokeMethod(valueField, "textEdited"));
        QTRY_COMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);

        // Toggle rule 2's list switch off: must preserve the invalid draft and keep both flags consistent.
        QQuickItem* listSwitch = findVisualChild(row2, QStringLiteral("ruleEnabledSwitch"));
        QVERIFY(listSwitch != nullptr);
        listSwitch->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(listSwitch, "toggled"));

        QTRY_COMPARE(row2->property("ruleEnabled").toBool(), false);
        QQuickItem* detailSwitch = findVisualChild(detailPane, QStringLiteral("detailEnabledSwitch"));
        QVERIFY(detailSwitch != nullptr);
        QTRY_COMPARE(detailSwitch->property("checked").toBool(), false);
        QCOMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);
        QCOMPARE(valueField->property("text").toString(), QString());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_vocabularyPickerToggleClosedAndKeyboardNavigation()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        initProps.insert(QStringLiteral("hostHeight"), 960);
        auto winObj = createQmlObject(engine, kRulesPageHostQml,
                                      QStringLiteral("qrc:/test/VocabPickerToggleKeyHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Select rule 2 (leaf appId == "org.kde.konsole").
        QQuickItem* row2 = nullptr;
        QTRY_VERIFY((row2 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule2Id)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row2, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);

        QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
        QVERIFY(detailPane != nullptr);

        // 1. Real mouse click on Add action opens picker; second real mouse click toggles it closed.
        QQuickItem* addActionBtn = nullptr;
        QTRY_VERIFY((addActionBtn = findVisualChild(detailPane, QStringLiteral("addActionButton"))) != nullptr);
        const QPoint addActionPt =
            addActionBtn->mapToScene(QPointF(addActionBtn->width() / 2.0, addActionBtn->height() / 2.0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, addActionPt);

        QObject* addActionPicker = findObjectChild(detailPane, QStringLiteral("addActionPicker"));
        QVERIFY(addActionPicker != nullptr);
        QTRY_COMPARE(addActionPicker->property("opened").toBool(), true);

        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, addActionPt);
        QTRY_COMPARE(addActionPicker->property("visible").toBool(), false);

        // 2. Keyboard navigation on RuleVocabularyButton: Down opens popup, Down from search focuses
        //    first visible item, Return picks it and closes popup.
        QQuickItem* fieldCombo = findVisualChild(detailPane, QStringLiteral("matchFieldCombo"));
        QVERIFY(fieldCombo != nullptr);
        fieldCombo->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(fieldCombo->hasActiveFocus());

        QTest::keyClick(window, Qt::Key_Down);
        QObject* popup = fieldCombo->property("popup").value<QObject*>();
        QVERIFY(popup != nullptr);
        QTRY_COMPARE(popup->property("opened").toBool(), true);

        auto* searchField =
            qobject_cast<QQuickItem*>(findObjectChild(popup, QStringLiteral("vocabularyPickerSearchField")));
        QVERIFY(searchField != nullptr);
        QTRY_VERIFY(searchField->hasActiveFocus());

        // Filter to "Window title" so the first visible item is deterministic ("title").
        searchField->setProperty("text", QStringLiteral("title"));
        QTRY_VERIFY(popup->property("filteredCount").toInt() >= 1);

        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(!searchField->hasActiveFocus());
        QQuickItem* focusedItem = window->activeFocusItem();
        QVERIFY(focusedItem != nullptr);
        QVERIFY(focusedItem->objectName().startsWith(QLatin1String("vocabPickerItem_")));

        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(popup->property("visible").toBool(), false);
        QTRY_COMPARE(popup->property("selectedId").toString(), QStringLiteral("title"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_narrowDeleteSelectedReturnsToList()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        initProps.insert(QStringLiteral("hostWidth"), 620);
        initProps.insert(QStringLiteral("hostHeight"), 760);
        auto winObj = createQmlObject(engine, kRulesPageHostQml,
                                      QStringLiteral("qrc:/test/NarrowDeleteSelectedHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);
        QCOMPARE(page->property("narrowLayout").toBool(), true);
        QCOMPARE(page->property("showingDetailInNarrow").toBool(), false);

        // Open rule 1 in narrow detail view.
        QQuickItem* row1 = nullptr;
        QTRY_VERIFY((row1 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule1Id)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row1, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("showingDetailInNarrow").toBool(), true);
        QCOMPARE(page->property("selectedRuleId").toString(), kSeedRule1Id);

        // Delete the selected rule -> must return to list view (`showingDetailInNarrow === false`).
        QQuickItem* delBtn = findVisualChild(page, QStringLiteral("detailDeleteButton"));
        QVERIFY(delBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(delBtn, "clicked"));

        QObject* confirm = findObjectChild(page, QStringLiteral("deleteRuleQuestion"));
        QVERIFY(confirm != nullptr);
        QTRY_COMPARE(confirm->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(confirm, "accepted"));
        QVERIFY(QMetaObject::invokeMethod(confirm, "close"));

        QTRY_COMPARE(page->property("filteredRules").toList().size(), 2);
        QCOMPARE(page->property("showingDetailInNarrow").toBool(), false);
        QQuickItem* listPane = findVisualChild(page, QStringLiteral("ruleListPane"));
        QVERIFY(listPane != nullptr && listPane->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_invalidDraftSwitchConfirmAndDiscard()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
        QVERIFY2(h.loaded, qPrintable(h.error));

        auto* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

        QStringList warnings;
        QQmlEngine engine;
        connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
            for (const QQmlError& err : list) {
                warnings.append(err.toString());
            }
        });

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(static_cast<QObject*>(rulesCtrl)));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj = createQmlObject(engine, kRulesPageHostQml,
                                      QStringLiteral("qrc:/test/InvalidDraftConfirmHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Select rule 2 and create an invalid inline draft.
        QQuickItem* row2 = nullptr;
        QTRY_VERIFY((row2 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule2Id)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row2, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);

        QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
        QVERIFY(detailPane != nullptr);
        QQuickItem* valueField = nullptr;
        QTRY_VERIFY((valueField = findVisualChild(detailPane, QStringLiteral("matchStringValueField"))) != nullptr);
        valueField->setProperty("text", QString());
        QVERIFY(QMetaObject::invokeMethod(valueField, "textEdited"));
        QTRY_COMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);

        // Attempt to switch to rule 3 -> discardDraftConfirm opens.
        QQuickItem* row3 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule3Id);
        QVERIFY(row3 != nullptr);
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row3, QStringLiteral("ruleHeaderButton")), "clicked"));

        QObject* discardConfirm = findObjectChild(page, QStringLiteral("discardInvalidDraftQuestion"));
        QVERIFY(discardConfirm != nullptr);
        QTRY_COMPARE(discardConfirm->property("opened").toBool(), true);

        // Cancel keeps selection on rule 2 and preserves the invalid draft.
        QVERIFY(QMetaObject::invokeMethod(discardConfirm, "close"));
        QTRY_COMPARE(discardConfirm->property("visible").toBool(), false);
        QCOMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);
        QCOMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);

        // Try switching again and accept Discard -> switches to rule 3 and clears invalid draft.
        QVERIFY(QMetaObject::invokeMethod(findVisualChild(row3, QStringLiteral("ruleHeaderButton")), "clicked"));
        QTRY_COMPARE(discardConfirm->property("opened").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(discardConfirm, "accepted"));
        QVERIFY(QMetaObject::invokeMethod(discardConfirm, "close"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule3Id);
        QCOMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), false);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), false);

        // Create an invalid draft on rule 3, then invoke controller.discard() -> clears draft and dirty.
        QTRY_VERIFY((valueField = findVisualChild(detailPane, QStringLiteral("matchStringValueField"))) != nullptr);
        valueField->setProperty("text", QString());
        QVERIFY(QMetaObject::invokeMethod(valueField, "textEdited"));
        QTRY_COMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), true);

        rulesCtrl->discard();
        QTRY_COMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), false);
        QCOMPARE(rulesCtrl->property("dirty").toBool(), false);
        QCOMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), false);
        QTRY_COMPARE(valueField->property("text").toString(), QStringLiteral("zoom"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_duplicateBuiltInUnderSystemFilterClearsFiltersAndKeepsSelectionOnEdit()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, true);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj = createQmlObject(engine, kRulesPageHostQml,
                                      QStringLiteral("qrc:/test/DuplicateBuiltInSystemFilterHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        // Switch quickFilter to "system" (Included) so only the built-in rule is visible.
        QQuickItem* sourceFilter = findVisualChild(page, QStringLiteral("rulesSourceFilter"));
        QVERIFY(sourceFilter != nullptr);
        QQuickItem* includedText = findVisualText(sourceFilter, QStringLiteral("Included"));
        QVERIFY(includedText != nullptr);
        const QPoint includedPt =
            includedText->mapToScene(QPointF(includedText->width() / 2.0, includedText->height() / 2.0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, includedPt);
        QTRY_COMPARE(page->property("quickFilter").toString(), QStringLiteral("system"));
        QCOMPARE(page->property("filteredRules").toList().size(), 1);
        QCOMPARE(page->property("selectedRuleId").toString(), kSeedManagedId);

        // Duplicate the built-in rule -> clears filters, reveals the new copy, and keeps it selected.
        QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
        QVERIFY(detailPane != nullptr);
        QQuickItem* dupBtn = findVisualChild(detailPane, QStringLiteral("builtInDuplicateButton"));
        QVERIFY(dupBtn != nullptr);
        QVERIFY(QMetaObject::invokeMethod(dupBtn, "clicked"));

        QTRY_COMPARE(page->property("quickFilter").toString(), QStringLiteral("all"));
        QCOMPARE(sourceFilter->property("value").toString(), QStringLiteral("all"));
        QCOMPARE(page->property("filteredRules").toList().size(), 5);
        const QString copyId = page->property("selectedRuleId").toString();
        QVERIFY(!copyId.isEmpty() && copyId != kSeedManagedId);
        QCOMPARE(detailPane->property("isManaged").toBool(), false);

        // Editing the new copy keeps selection on copyId (even when searchText stops matching mid-edit).
        QQuickItem* nameField = nullptr;
        QTRY_VERIFY((nameField = findVisualChild(detailPane, QStringLiteral("ruleNameField"))) != nullptr);
        nameField->setProperty("text", QStringLiteral("My Picture in Picture"));
        QVERIFY(QMetaObject::invokeMethod(nameField, "textEdited"));
        QCOMPARE(page->property("selectedRuleId").toString(), copyId);

        page->setProperty("searchText", QStringLiteral("My Picture"));
        QTRY_COMPARE(page->property("filteredRules").toList().size(), 1);
        QCOMPARE(page->property("selectedRuleId").toString(), copyId);

        nameField->setProperty("text", QStringLiteral("Renamed Away"));
        QVERIFY(QMetaObject::invokeMethod(nameField, "textEdited"));
        QCOMPARE(page->property("selectedRuleId").toString(), copyId);

        QVariantMap persisted;
        QVERIFY(QMetaObject::invokeMethod(rulesCtrl, "ruleJson", Q_RETURN_ARG(QVariantMap, persisted),
                                          Q_ARG(QString, copyId)));
        QCOMPARE(persisted.value(QStringLiteral("name")).toString(), QStringLiteral("Renamed Away"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void splitView_reorderWithInvalidDraftPreservesNewPriorityOnFix()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, false);
        });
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

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
        initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
        initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
        auto winObj = createQmlObject(engine, kRulesPageHostQml,
                                      QStringLiteral("qrc:/test/ReorderInvalidDraftPriorityHost.qml"), initProps);
        QVERIFY(winObj != nullptr);
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto* page = winObj->property("pageItem").value<QQuickItem*>();
        QVERIFY(page != nullptr);

        QTRY_COMPARE(filteredRuleIdAt(page, 0), kSeedRule1Id);
        QCOMPARE(filteredRuleIdAt(page, 1), kSeedRule2Id);
        QCOMPARE(filteredRuleIdAt(page, 2), kSeedRule3Id);

        // Select rule 2 (priority 32) and create an invalid inline draft.
        QQuickItem* row2 = findVisualChild(page, QStringLiteral("ruleRow_") + kSeedRule2Id);
        QVERIFY(row2 != nullptr);
        QQuickItem* row2Header = findVisualChild(row2, QStringLiteral("ruleHeaderButton"));
        QVERIFY(row2Header != nullptr);
        QVERIFY(QMetaObject::invokeMethod(row2Header, "clicked"));
        QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule2Id);

        QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
        QVERIFY(detailPane != nullptr);
        QQuickItem* valueField = nullptr;
        QTRY_VERIFY((valueField = findVisualChild(detailPane, QStringLiteral("matchStringValueField"))) != nullptr);
        valueField->setProperty("text", QString());
        QVERIFY(QMetaObject::invokeMethod(valueField, "textEdited"));
        QTRY_COMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);

        // Reorder selected rule 2 up to slot 0 while its invalid draft is active.
        row2Header->forceActiveFocus();
        QTRY_VERIFY(row2Header->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Up, Qt::AltModifier);
        QTRY_COMPARE(filteredRuleIdAt(page, 0), kSeedRule2Id);
        QCOMPARE(filteredRuleIdAt(page, 1), kSeedRule1Id);

        QVariantMap afterMove;
        QVERIFY(QMetaObject::invokeMethod(rulesCtrl, "ruleJson", Q_RETURN_ARG(QVariantMap, afterMove),
                                          Q_ARG(QString, kSeedRule2Id)));
        const int movedPriority = afterMove.value(QStringLiteral("priority")).toInt();
        QCOMPARE(movedPriority, 48);
        QCOMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), true);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), true);
        QCOMPARE(valueField->property("text").toString(), QString());

        // Fix the invalid draft -> must preserve the new reordered priority (48), not revert to 32.
        valueField->setProperty("text", QStringLiteral("org.kde.konsole.fixed"));
        QVERIFY(QMetaObject::invokeMethod(valueField, "textEdited"));
        QTRY_COMPARE(detailPane->property("hasLocalInvalidDraft").toBool(), false);
        QCOMPARE(rulesCtrl->property("hasInvalidDraft").toBool(), false);

        QVariantMap afterFix;
        QVERIFY(QMetaObject::invokeMethod(rulesCtrl, "ruleJson", Q_RETURN_ARG(QVariantMap, afterFix),
                                          Q_ARG(QString, kSeedRule2Id)));
        QCOMPARE(afterFix.value(QStringLiteral("priority")).toInt(), movedPriority);
        QCOMPARE(afterFix.value(QStringLiteral("match")).toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("org.kde.konsole.fixed"));
        QCOMPARE(filteredRuleIdAt(page, 0), kSeedRule2Id);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }

    void render_darkAndLightRulesPage()
    {
        ModuleHarness h([](const QString& configPath) {
            writeSampleRulesFile(configPath, true);
        });
        QVERIFY2(h.loaded, qPrintable(h.error));

        QObject* rulesCtrl = h.controller(QStringLiteral("rules"));
        QVERIFY(rulesCtrl != nullptr);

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

        auto captureSplit = [&](bool dark, const QString& filename, int w, int hPx, bool openPicker,
                                bool showNarrowDetail) {
            QVariantMap initProps;
            initProps.insert(QStringLiteral("pageUrl"), h.qmlSource(QStringLiteral("rules")));
            initProps.insert(QStringLiteral("ruleController"), QVariant::fromValue(rulesCtrl));
            initProps.insert(QStringLiteral("appController"), QVariant::fromValue(static_cast<QObject*>(&h.app)));
            initProps.insert(QStringLiteral("darkMode"), dark);
            initProps.insert(QStringLiteral("hostWidth"), w);
            initProps.insert(QStringLiteral("hostHeight"), hPx);
            auto winObj = createQmlObject(engine, kRulesPageHostQml,
                                          QStringLiteral("qrc:/test/RenderRules_") + filename + QStringLiteral(".qml"),
                                          initProps);
            QVERIFY(winObj != nullptr);
            auto* window = qobject_cast<QQuickWindow*>(winObj.get());
            QVERIFY(window != nullptr);
            QVERIFY(QTest::qWaitForWindowExposed(window));

            auto* page = winObj->property("pageItem").value<QQuickItem*>();
            QVERIFY(page != nullptr);
            QTRY_COMPARE(page->property("selectedRuleId").toString(), kSeedRule1Id);

            if (showNarrowDetail) {
                page->setProperty("showingDetailInNarrow", true);
                QTRY_VERIFY(findVisualChild(page, QStringLiteral("detailBackButton")) != nullptr
                            && findVisualChild(page, QStringLiteral("detailBackButton"))->isVisible());
            }
            if (openPicker) {
                QQuickItem* detailPane = findVisualChild(page, QStringLiteral("ruleDetailPane"));
                QVERIFY(detailPane != nullptr);
                QQuickItem* addCondBtn = nullptr;
                QTRY_VERIFY((addCondBtn = findVisualChild(detailPane, QStringLiteral("addConditionButton")))
                            != nullptr);
                QVERIFY(QMetaObject::invokeMethod(addCondBtn, "clicked"));
                QObject* picker = nullptr;
                QTRY_VERIFY((picker = findOpenedObjectChild(detailPane, QStringLiteral("addConditionPicker")))
                            != nullptr);
            }
            QTest::qWait(80);

            const QImage img = window->grabWindow();
            QVERIFY(imageHasVisualVariance(img));
            if (!renderDir.isEmpty()) {
                QVERIFY2(img.save(QDir(renderDir).filePath(filename)), qPrintable(filename));
            }
        };

        captureSplit(true, QStringLiteral("rules-split-dark.png"), 1100, 760, false, false);
        if (QTest::currentTestFailed()) {
            return;
        }
        captureSplit(false, QStringLiteral("rules-split-light.png"), 1100, 760, false, false);
        if (QTest::currentTestFailed()) {
            return;
        }
        captureSplit(true, QStringLiteral("rules-picker-dark.png"), 1100, 760, true, false);
        if (QTest::currentTestFailed()) {
            return;
        }
        captureSplit(true, QStringLiteral("rules-narrow-dark.png"), 620, 760, false, true);
        if (QTest::currentTestFailed()) {
            return;
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementRulesRows)
#include "test_placement_rules_rows.moc"
