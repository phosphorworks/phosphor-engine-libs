// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// An assignment switches on a rule that the user switched off. The rule list
// shows that while it is open, also for a switch that the user clicked in it.

#include "qmlsource.h"
#include "rules/rulecontroller.h"

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorRules/RuleStoreWatcher.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>
#include <optional>

using namespace PhosphorPlacementSettings;

namespace {

// The list as RulesPage.qml has it, with the handler that builds its rows again.
const QByteArray kScene = R"(
import QtQuick
import org.phosphor.placementsettings

Window {
    id: page

    property int modelRevision: 0

    width: 940
    height: 200

    Connections {
        function onCountChanged() {
            page.modelRevision++;
        }

        function onDataChanged() {
            page.modelRevision++;
        }

        target: ruleController.model
    }

    RuleSectionList {
        width: parent.width
        rules: {
            void (page.modelRevision);
            return ruleController.rulesSnapshot();
        }
        controller: ruleController
        matchFieldOptions: []
        actionTypeOptions: []
        onToggleRequested: function (ruleId, enabled) {
            ruleController.setRuleEnabled(ruleId, enabled);
        }
    }
}
)";

/// The switch of the first row below @p item.
QQuickItem* findSwitch(QQuickItem* item)
{
    if (item->objectName() == QLatin1String("ruleEnabledSwitch")) {
        return item;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* const child : children) {
        if (QQuickItem* const found = findSwitch(child)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

class TestRuleRowLiveSwitch : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));
    }

    void assignment_switchesTheRowOn()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("rules.json"));
        const QString screen = QStringLiteral("screen-a");
        // The engine and the settings program each have a store on the file.
        PhosphorRules::RuleStore engineStore(path);
        PhosphorZones::LayoutRegistry registry(&engineStore, QStringLiteral("phosphor-test/layouts"));
        const QString layout = QUuid::createUuid().toString();
        QVERIFY(engineStore.setAllRules({PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Mine"), screen, 0, QString(), QStringLiteral("snapping"), layout, QString(), 5,
            QString())}));
        PhosphorRules::RuleStore pageStore(path);
        pageStore.load();
        PhosphorRules::RuleStoreWatcher watcher(pageStore);
        watcher.start();
        RuleController controller(QStringLiteral("rules"), &pageStore);

        QQmlEngine engine;
        engine.rootContext()->setContextProperty(QStringLiteral("ruleController"), &controller);
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl(QStringLiteral("file:///test_rule_row_live_switch/Scene.qml")));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        const std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* const window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto isOn = [window] {
            const QQuickItem* const found = findSwitch(window->contentItem());
            return found ? std::optional(found->property("checked").toBool()) : std::nullopt;
        };
        QTRY_COMPARE(isOn(), std::optional(true));

        // The user switches it off here, and saves.
        QQuickItem* const toggle = findSwitch(window->contentItem());
        QVERIFY(toggle != nullptr);
        toggle->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggled"));
        QTRY_COMPARE(isOn(), std::optional(false));
        controller.apply();
        QVERIFY(!controller.isDirty());
        engineStore.load();
        QVERIFY(!engineStore.ruleSet().rules().constFirst().enabled);

        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Snapping;
        entry.snappingLayout = layout;
        registry.setAssignmentEntryDirect(screen, 0, QString(), entry);
        QVERIFY(engineStore.ruleSet().rules().constFirst().enabled);
        QTRY_COMPARE(isOn(), std::optional(true));
        QVERIFY(!controller.isDirty());
    }

    /// The scene above has the handlers of the page.
    void page_buildsItsRowsAgain()
    {
        const QString page = PlacementTest::readModuleFile(QStringLiteral("qml/pages/rules/RulesPage.qml"));
        const qsizetype handler = page.indexOf(QStringLiteral("function onCountChanged()"));
        QVERIFY(handler >= 0);
        QVERIFY(page.mid(handler, 80).contains(QStringLiteral("page.modelRevision++")));
        QVERIFY(page.contains(QStringLiteral("rules: page.filteredRules")));
    }
};

QTEST_MAIN(TestRuleRowLiveSwitch)
#include "test_rule_row_live_switch.moc"
