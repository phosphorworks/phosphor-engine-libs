// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <QDir>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

namespace {

using PhosphorEngineRuntime::LayoutService;
using PhosphorZones::AssignmentEntry;
using PhosphorZones::LayoutRegistry;
using PhosphorZones::ScrollingTemplate;
using PhosphorZones::ScrollingTemplateStore;

QString makeTemplateJson(const QString& name)
{
    ScrollingTemplate templ;
    templ.name = name;
    templ.columns = {{0.6, 0}, {0.4, 1}};
    return QString::fromUtf8(QJsonDocument(templ.toJson()).toJson(QJsonDocument::Compact));
}

struct IsolatedEnv
{
    QTemporaryDir tempDir;
    QString oldConfigHome;
    QString oldDataHome;

    IsolatedEnv()
    {
        if (!tempDir.isValid()) {
            qFatal("Failed to create temporary directory for test");
        }
        oldConfigHome = qEnvironmentVariable("XDG_CONFIG_HOME");
        oldDataHome = qEnvironmentVariable("XDG_DATA_HOME");
        qputenv("XDG_CONFIG_HOME", tempDir.path().toUtf8());
        qputenv("XDG_DATA_HOME", tempDir.path().toUtf8());
    }

    ~IsolatedEnv()
    {
        if (oldConfigHome.isEmpty()) {
            qunsetenv("XDG_CONFIG_HOME");
        } else {
            qputenv("XDG_CONFIG_HOME", oldConfigHome.toUtf8());
        }
        if (oldDataHome.isEmpty()) {
            qunsetenv("XDG_DATA_HOME");
        } else {
            qputenv("XDG_DATA_HOME", oldDataHome.toUtf8());
        }
    }
};

} // namespace

class TestLayoutServiceScrolling : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-layout-service-scrolling"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    /// Deleting a scrolling template bound to a quick layout slot emits
    /// quickLayoutSlotsChanged exactly once through LayoutRegistry forwarding.
    void deleteScrollingTemplateEmitsQuickLayoutSlotsChangedOnceWhenBound()
    {
        IsolatedEnv env;
        const QString layoutDir = env.tempDir.filePath(QStringLiteral("layouts"));
        QVERIFY(QDir().mkpath(layoutDir));

        PhosphorRules::RuleStore ruleStore(env.tempDir.filePath(QStringLiteral("rules.json")));
        ScrollingTemplateStore templateStore(QStringLiteral("test-layout-service-scrolling/scrolling-templates"));
        templateStore.setLiveReload(false);
        templateStore.loadTemplates();

        LayoutRegistry registry(&ruleStore, QStringLiteral("test-layout-service-scrolling/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.setScrollingTemplateStore(&templateStore);
        registry.loadLayouts();
        registry.loadAssignments();

        LayoutService service(&registry);

        const QString templateId = service.saveScrollingTemplate(makeTemplateJson(QStringLiteral("Bound Template")));
        QVERIFY(!templateId.isEmpty());

        registry.setQuickLayoutSlot(AssignmentEntry::Scrolling, 1, templateId);
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Scrolling).value(1), templateId);

        QSignalSpy slotsChanged(&service, &LayoutService::quickLayoutSlotsChanged);
        QVERIFY(service.deleteScrollingTemplate(templateId));

        QCOMPARE(slotsChanged.count(), 1);
        QVERIFY(!registry.quickLayoutSlots(AssignmentEntry::Scrolling).contains(1));
        QVERIFY(!templateStore.contains(QUuid::fromString(templateId)));
    }

    /// Deleting a scrolling template that no quick slot references emits
    /// quickLayoutSlotsChanged zero times, even when an assignment rule
    /// references that template.
    void deleteScrollingTemplateDoesNotEmitQuickLayoutSlotsChangedWhenUnbound()
    {
        IsolatedEnv env;
        const QString layoutDir = env.tempDir.filePath(QStringLiteral("layouts"));
        QVERIFY(QDir().mkpath(layoutDir));

        PhosphorRules::RuleStore ruleStore(env.tempDir.filePath(QStringLiteral("rules.json")));
        ScrollingTemplateStore templateStore(QStringLiteral("test-layout-service-scrolling/scrolling-templates"));
        templateStore.setLiveReload(false);
        templateStore.loadTemplates();

        LayoutRegistry registry(&ruleStore, QStringLiteral("test-layout-service-scrolling/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.setScrollingTemplateStore(&templateStore);
        registry.loadLayouts();
        registry.loadAssignments();

        LayoutService service(&registry);

        const QString boundId = service.saveScrollingTemplate(makeTemplateJson(QStringLiteral("Bound")));
        const QString ruleOnlyId = service.saveScrollingTemplate(makeTemplateJson(QStringLiteral("Rule Only")));
        const QString unusedId = service.saveScrollingTemplate(makeTemplateJson(QStringLiteral("Unused")));
        QVERIFY(!boundId.isEmpty() && !ruleOnlyId.isEmpty() && !unusedId.isEmpty());

        registry.setQuickLayoutSlot(AssignmentEntry::Scrolling, 1, boundId);
        AssignmentEntry entry;
        entry.mode = AssignmentEntry::Scrolling;
        entry.scrollingTemplateLayout = ruleOnlyId;
        registry.setAssignmentEntryDirect(QStringLiteral("HDMI-1"), 0, QString(), entry);
        QCOMPARE(registry.assignmentEntryForScreen(QStringLiteral("HDMI-1"), 0, QString()).scrollingTemplateLayout,
                 ruleOnlyId);

        QSignalSpy slotsChanged(&service, &LayoutService::quickLayoutSlotsChanged);

        // Deleting a template referenced only by an assignment rule scrubs the
        // rule without touching any quick slot.
        QVERIFY(service.deleteScrollingTemplate(ruleOnlyId));
        QCOMPARE(slotsChanged.count(), 0);
        QCOMPARE(registry.assignmentEntryForScreen(QStringLiteral("HDMI-1"), 0, QString()).scrollingTemplateLayout,
                 QString(PhosphorZones::NoScrollingTemplate));
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Scrolling).value(1), boundId);

        // Deleting an unreferenced template also emits zero slot signals.
        QVERIFY(service.deleteScrollingTemplate(unusedId));
        QCOMPARE(slotsChanged.count(), 0);
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Scrolling).value(1), boundId);
    }
};

QTEST_MAIN(TestLayoutServiceScrolling)
#include "test_layout_service_scrolling.moc"
