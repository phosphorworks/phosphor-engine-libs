// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// What the `placement` module shows in the window outside its pages: the
// enable switch of each placement group, the notice of an unreadable config
// file, the footer message of a staged profile switch, the sidebar header,
// and a notification for a refusal.

#include "helpers/ModuleHarness.h"

#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/Notice.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageToggle.h>
#include <PhosphorControl/StagingDomain.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>

#include <QFile>
#include <QQmlPropertyMap>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

using PhosphorControl::Notice;
using PhosphorControl::PageToggle;
using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

PageToggle* toggleOf(const ModuleHarness& h, const QString& localId)
{
    return h.host->pageToggles(ModuleHarness::moduleId()).value(ModuleHarness::scoped(localId));
}

/// Flip the first switch setting of the page @p localId that is not
/// @p except, as the page does. Returns its anchor, or empty when the page
/// has none.
QString flipASwitch(const ModuleHarness& h, const QString& localId, const QString& except = QString())
{
    auto* page = qobject_cast<PhosphorControl::ConfigPageController*>(h.controller(localId));
    if (page == nullptr) {
        return QString();
    }
    for (const QString& anchor : page->anchors()) {
        if (anchor == except) {
            continue;
        }
        const QVariant value = page->values()->value(anchor);
        if (value.typeId() == QMetaType::Bool) {
            page->values()->setProperty(anchor.toUtf8().constData(), !value.toBool());
            return anchor;
        }
    }
    return QString();
}

} // namespace

class TestPlacementModuleChrome : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The snapping, tiling and scrolling groups have a switch, and the
    /// workspaces group has one when the host has dynamic workspaces. Each
    /// shows its feature's state and names its action.
    void toggles_onEachGroup()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QStringList groups{QStringLiteral("snapping"), QStringLiteral("tiling"), QStringLiteral("scrolling")};
        if (PhosphorEngineRuntime::placementSettingsHost().supportsDynamicWorkspaces) {
            groups << QStringLiteral("workspaces");
        }
        QCOMPARE(h.host->pageToggles(ModuleHarness::moduleId()).size(), groups.size());
        for (const QString& group : groups) {
            PageToggle* toggle = toggleOf(h, group);
            QVERIFY2(toggle != nullptr, qPrintable(group));
            QVERIFY2(toggle->accessibleName().startsWith(QLatin1String("Enable ")), qPrintable(group));
            QCOMPARE(toggle->uncheckConfirmationAction(), QStringLiteral("Discard and Disable"));
            // Nothing is unsaved, so turning it off asks nothing.
            QVERIFY2(toggle->uncheckConfirmation().isEmpty(), qPrintable(group));
            QCOMPARE(h.app.pageToggle(ModuleHarness::scoped(group)), toggle);
        }
    }

    /// A request flips the feature, which the switch then shows, and the
    /// change is unsaved.
    void toggle_requestFlipsTheFeature()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        PageToggle* toggle = toggleOf(h, QStringLiteral("tiling"));
        QVERIFY(toggle != nullptr);
        const bool before = toggle->isChecked();
        toggle->requestChecked(!before);
        QTRY_COMPARE(toggle->isChecked(), !before);
        QTRY_VERIFY(h.app.isDirty());
        toggle->requestChecked(before);
        QTRY_COMPARE(toggle->isChecked(), before);
    }

    /// While a group holds unsaved edits, turning it off asks first, and the
    /// switch-off discards them. The switch-off itself stays unsaved.
    void toggle_offWithUnsavedEditsAsksAndDiscards()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        PageToggle* toggle = toggleOf(h, QStringLiteral("snapping"));
        QVERIFY(toggle != nullptr);
        if (!toggle->isChecked()) {
            toggle->requestChecked(true);
            QTRY_VERIFY(toggle->isChecked());
            h.app.applyAll();
            QTRY_VERIFY(!h.app.isDirty());
        }
        // An edit of another setting, since the switch-off writes the
        // enable setting itself.
        const QString anchor =
            flipASwitch(h, QStringLiteral("snapping-overlay-behavior"), QStringLiteral("snappingEnabled"));
        QVERIFY(!anchor.isEmpty());
        QTRY_VERIFY(h.app.isDirty());
        QTRY_COMPARE(toggle->uncheckConfirmation(),
                     QStringLiteral("Disabling Snapping will discard your unsaved Snapping changes. Continue?"));

        toggle->requestChecked(false);
        QTRY_VERIFY(!toggle->isChecked());
        auto* page = qobject_cast<PhosphorControl::ConfigPageController*>(
            h.controller(QStringLiteral("snapping-overlay-behavior")));
        QVERIFY(page != nullptr);
        QTRY_VERIFY(!page->isModified(anchor));
        // The switch-off is an unsaved edit of its own, which Save applies.
        QVERIFY(h.app.isDirty());
    }

    /// An unreadable config file shows a warning that names it.
    void notice_followsAnUnreadableConfigFile()
    {
        QString path;
        bool written = false;
        ModuleHarness h([&path, &written](const QString& configPath) {
            path = configPath;
            QFile file(configPath);
            // A QVERIFY here would only leave the lambda, so the test checks
            // the result after the harness is made.
            written = file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write("{ this is not json") > 0;
        });
        QVERIFY2(written, qPrintable(path));
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QList<Notice*> notices = h.host->notices(ModuleHarness::moduleId());
        QCOMPARE(notices.size(), 2);
        Notice* notice = notices.first();
        QVERIFY(notice != nullptr);
        QCOMPARE(notice->severity(), Notice::Severity::Warning);
        QVERIFY(!notice->text().isEmpty());
        QVERIFY(notice->detail().contains(QLatin1String("cannot be read")));
        QVERIFY(h.app.notices().contains(notice));
    }

    /// A config file that its host could not migrate has a notice of its own, and nothing else blames the file.
    void notice_tellsOfAFileThatIsNotConverted()
    {
        const auto host = PhosphorEngineRuntime::configMigrationHost();
        const auto restore = qScopeGuard([host] {
            PhosphorEngineRuntime::setConfigMigrationHost(host);
        });
        auto changed = host;
        changed.schemaVersion = 3;
        PhosphorEngineRuntime::setConfigMigrationHost(changed);
        bool written = false;
        ModuleHarness h([&written](const QString& configPath) {
            QFile file(configPath);
            written = file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                && file.write(R"({"_version": 2, "Old": {}})") > 0;
        });
        QVERIFY(written);
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QList<Notice*> notices = h.host->notices(ModuleHarness::moduleId());
        QCOMPARE(notices.size(), 2);
        QVERIFY2(notices.first()->text().contains(QLatin1String("could not be converted")),
                 qPrintable(notices.first()->text()));
    }

    /// A readable config file shows no notice.
    void notice_emptyForAReadableFile()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QList<Notice*> notices = h.host->notices(ModuleHarness::moduleId());
        QCOMPARE(notices.size(), 2);
        QVERIFY(notices.first()->text().isEmpty());
        QVERIFY(notices.at(1)->text().isEmpty());
    }

    /// A staged profile switch makes the footer say which profile Apply
    /// activates.
    void footer_namesTheStagedProfile()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        Notice* message = h.host->unsavedChangesMessage(ModuleHarness::moduleId());
        QVERIFY(message != nullptr);
        QVERIFY(message->text().isEmpty());

        QObject* store = h.parts(QStringLiteral("profiles")).value(QStringLiteral("profiles")).value<QObject*>();
        QVERIFY(store != nullptr);
        QString work;
        QString home;
        QVERIFY(QMetaObject::invokeMethod(store, "createProfile", Q_RETURN_ARG(QString, work),
                                          Q_ARG(QString, QStringLiteral("Work")), Q_ARG(QString, QString()),
                                          Q_ARG(QString, QString())));
        QVERIFY(QMetaObject::invokeMethod(store, "createProfile", Q_RETURN_ARG(QString, home),
                                          Q_ARG(QString, QStringLiteral("Home")), Q_ARG(QString, QString()),
                                          Q_ARG(QString, QString())));
        QVERIFY(!work.isEmpty());
        h.app.applyAll();
        QTRY_VERIFY(!h.app.isDirty());
        QVERIFY(message->text().isEmpty());

        bool activated = false;
        QVERIFY(
            QMetaObject::invokeMethod(store, "activateProfile", Q_RETURN_ARG(bool, activated), Q_ARG(QString, work)));
        QVERIFY(activated);
        QTRY_COMPARE(message->text(), QStringLiteral("Unsaved changes. Apply activates the profile “Work”."));
        QCOMPARE(h.app.unsavedChangesMessage(), message->text());

        h.app.discardAll();
        QTRY_VERIFY(message->text().isEmpty());
    }

    /// The primary module shows the profile switcher over its Profiles page.
    void sidebarHeader_isTheProfileSwitcher()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QCOMPARE(h.app.sidebarHeaderSource(),
                 QUrl(QStringLiteral(
                     "qrc:/qt/qml/org/phosphor/placementsettings/qml/pages/profiles/ProfileSwitcherHeader.qml")));
        QCOMPARE(h.app.sidebarHeaderObject(), h.controller(QStringLiteral("profiles")));
    }

    /// A Reset that the page cannot do says so in the window.
    void notification_onARefusedReset()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QSignalSpy notified(&h.app, &PhosphorControl::ApplicationController::notificationRequested);
        PhosphorControl::PageController* library = h.controller(QStringLiteral("snapping-layouts"));
        QVERIFY(library != nullptr);
        library->resetToDefaults();
        QTRY_COMPARE(notified.count(), 1);
        QCOMPARE(notified.first().first().toString(), QStringLiteral("This page cannot be reset."));
    }

    /// The text of a reset that changed only the lists in the rules file. The
    /// test sends the reason itself, because this needs two failed writes.
    void notification_onAResetOfTheDisableListsOnly()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QSignalSpy notified(&h.app, &PhosphorControl::ApplicationController::notificationRequested);
        auto* const edits = h.parts(QStringLiteral("general")).value(QStringLiteral("edits")).value<QObject*>();
        QVERIFY(edits != nullptr);
        QVERIFY(QMetaObject::invokeMethod(edits, "resetFailed", Q_ARG(QString, QString()),
                                          Q_ARG(QString, QStringLiteral("only-disable-lists-reset"))));
        QTRY_COMPARE(notified.count(), 1);
        const QString text = notified.first().first().toString();
        QVERIFY2(text.contains(QLatin1String("could not be put back")), qPrintable(text));
    }

    /// Restore Defaults with a rules file that cannot be read names the file.
    void notification_onAResetWithBrokenRules()
    {
        QString rules;
        bool written = false;
        ModuleHarness h([&rules, &written](const QString& configPath) {
            rules = PhosphorEngineRuntime::ConfigDefaults::rulesFilePathBeside(configPath);
            QFile file(rules);
            written = file.open(QIODevice::WriteOnly) && file.write("{ this is not json") > 0;
        });
        QVERIFY2(written, qPrintable(rules));
        QVERIFY2(h.loaded, qPrintable(h.error));
        QSignalSpy notified(&h.app, &PhosphorControl::ApplicationController::notificationRequested);
        auto* const edits = h.parts(QStringLiteral("general")).value(QStringLiteral("edits")).value<QObject*>();
        QVERIFY(edits != nullptr);
        QVERIFY(QMetaObject::invokeMethod(edits, "resetAll"));
        QTRY_COMPARE(notified.count(), 1);
        const QString text = notified.first().first().toString();
        QVERIFY2(text.startsWith(QLatin1String("Nothing was reset")) && text.contains(rules), qPrintable(text));
    }

    /// Settings apply failures from the placement service format each error
    /// shape cleanly and ignore empty error lists.
    void notification_onSettingsApplyFailed()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QSignalSpy notified(&h.app, &PhosphorControl::ApplicationController::notificationRequested);
        auto* const edits = h.parts(QStringLiteral("general")).value(QStringLiteral("edits")).value<QObject*>();
        QVERIFY(edits != nullptr);
        QVERIFY(edits->parent() != nullptr);
        QObject* configFile = nullptr;
        for (QObject* child : edits->parent()->children()) {
            if (child && child->metaObject()->indexOfSignal("applyFailed(QString,QVariantList)") >= 0) {
                configFile = child;
                break;
            }
        }
        QVERIFY(configFile != nullptr);

        const auto emitApplyFailed = [configFile](const QString& file, const QVariantList& errors) {
            return QMetaObject::invokeMethod(configFile, "applyFailed", Q_ARG(QString, file),
                                             Q_ARG(QVariantList, errors));
        };

        // 1. Empty error list produces no notification.
        QVERIFY(emitApplyFailed(QStringLiteral("config.json"), QVariantList{}));
        QCOMPARE(notified.count(), 0);

        // 2. Unreadable entry reports file read failure.
        QVERIFY(emitApplyFailed(QStringLiteral("config.json"),
                                QVariantList{QVariantMap{{QStringLiteral("key"), QString()},
                                                         {QStringLiteral("reason"), QStringLiteral("unreadable")}}}));
        QCOMPARE(notified.count(), 1);
        QCOMPARE(notified.at(0).at(0).toString(), QStringLiteral("The placement service could not read config.json."));

        // 3. Single keyed error names the key and file.
        QVERIFY(emitApplyFailed(QStringLiteral("config.json"),
                                QVariantList{QVariantMap{{QStringLiteral("key"), QStringLiteral("shaderFrameRate")},
                                                         {QStringLiteral("reason"), QStringLiteral("refused")}}}));
        QCOMPARE(notified.count(), 2);
        QCOMPARE(notified.at(1).at(0).toString(),
                 QStringLiteral("The placement service did not apply shaderFrameRate from config.json."));

        // 4. Single keyless error uses singular phrasing.
        QVERIFY(emitApplyFailed(QStringLiteral("config.json"),
                                QVariantList{QVariantMap{{QStringLiteral("key"), QString()},
                                                         {QStringLiteral("reason"), QStringLiteral("changed")}}}));
        QCOMPARE(notified.count(), 3);
        QCOMPARE(notified.at(2).at(0).toString(),
                 QStringLiteral("The placement service did not apply a setting from config.json."));

        // 5. Mixed keyed + keyless uses total error count.
        QVERIFY(emitApplyFailed(QStringLiteral("config.json"),
                                QVariantList{QVariantMap{{QStringLiteral("key"), QStringLiteral("shaderFrameRate")},
                                                         {QStringLiteral("reason"), QStringLiteral("refused")}},
                                             QVariantMap{{QStringLiteral("key"), QString()},
                                                         {QStringLiteral("reason"), QStringLiteral("changed")}}}));
        QCOMPARE(notified.count(), 4);
        QCOMPARE(notified.at(3).at(0).toString(),
                 QStringLiteral("The placement service did not apply 2 settings from config.json."));

        // 6. Multiple keyed errors use distinct key count.
        QVERIFY(emitApplyFailed(QStringLiteral("config.json"),
                                QVariantList{QVariantMap{{QStringLiteral("key"), QStringLiteral("shaderFrameRate")},
                                                         {QStringLiteral("reason"), QStringLiteral("refused")}},
                                             QVariantMap{{QStringLiteral("key"), QStringLiteral("adjacentThreshold")},
                                                         {QStringLiteral("reason"), QStringLiteral("changed")}},
                                             QVariantMap{{QStringLiteral("key"), QStringLiteral("shaderFrameRate")},
                                                         {QStringLiteral("reason"), QStringLiteral("changed")}}}));
        QCOMPARE(notified.count(), 5);
        QCOMPARE(notified.at(4).at(0).toString(),
                 QStringLiteral("The placement service did not apply 2 settings from config.json."));
    }
};

QTEST_MAIN(TestPlacementModuleChrome)
#include "test_placement_module_chrome.moc"
