// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_profiles_page_staging.cpp
 * @brief The Profiles page: the "unsaved changes" mark and Apply and Discard
 *        of the staged active profile.
 *
 * Activating a profile stages it: the active profile pointer changes only on
 * Save. ProfilePageController holds the staged pointer as a staging domain.
 * The page object is a ConfigPage with parts, and the staging controller is a
 * headless domain attached to it. These cases register both with an
 * ApplicationController as the composition root does, and check what the window
 * reads: the `dirty` property that the footer message follows, the dirty mark
 * of the app, the "placement:profiles" entry of dirtyPageIds() (the list that a failed
 * Apply on close shows), and what Apply and Discard do with the pointer.
 *
 * They also check that the page QML reads its parts, and that the profiles
 * live beside the config file that the store opens. test_settings_catalog
 * covers the shared catalog part.
 */

#include "placementsettingsnamespace.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QUuid>

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/Settings.h>

#include "helpers/IsolatedConfigGuard.h"
#include "pageids.h"
#include "pages/configpage.h"
#include "pages/profilepagecontroller.h"
#include "pages/settingsvaluesource.h"
#include "rules/rulecontroller.h"
#include "stores/profilestore.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// The objects of the Profiles page, registered as the settings app
/// registers them.
struct Fixture
{
    IsolatedConfigGuard guard;
    Settings settings;
    SettingsValueSource values{settings};
    QObject rulesOwner;
    QObject owner;
    RuleController* rules = new RuleController(scopedPageId(QStringLiteral("rules")), &rulesOwner);
    ProfilePageController* profiles = new ProfilePageController(settings, *rules, &owner);
    ConfigPage* page =
        new ConfigPage(scopedPageId(QStringLiteral("profiles")), values, {},
                       {{QStringLiteral("profiles"), QVariant::fromValue<QObject*>(profiles->bridge())}}, &owner);
    PhosphorControl::ApplicationController app;

    Fixture()
    {
        app.registerDomain(profiles);
        app.registerPage(page, QString(), QStringLiteral("Profiles"),
                         QUrl(QStringLiteral("qrc:/pages/profiles/ProfilesPage.qml")));
        app.attachDomainToPage(profiles, scopedPageId(QStringLiteral("profiles")));
    }

    ProfileStore* store() const
    {
        return profiles->bridge();
    }

    bool rowActive(const QString& id) const
    {
        const QVariantList rows = store()->availableProfiles();
        for (const QVariant& row : rows) {
            const QVariantMap map = row.toMap();
            if (map.value(QStringLiteral("id")).toString() == id) {
                return map.value(QStringLiteral("active")).toBool();
            }
        }
        return false;
    }
};

} // namespace

QString readSource(const char* relativePath)
{
    return PlacementTest::readModuleFile(QString(QLatin1String(relativePath)));
}

class TestProfilesPageStaging : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// With no activation, nothing is staged.
    void start_isClean()
    {
        Fixture f;
        QVERIFY(!f.profiles->property("dirty").toBool());
        QVERIFY(!f.app.isDirty());
        QVERIFY(!f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("profiles"))));
    }

    /// A new profile matches the current settings, so it becomes the staged
    /// active profile at once: the page is dirty until Save.
    void create_stagesTheNewProfile()
    {
        Fixture f;
        QSignalSpy pageDirty(f.profiles, &PhosphorControl::StagingDomain::dirtyChanged);
        const QString id = f.store()->createProfile(QStringLiteral("Work"), QString(), QString());
        QVERIFY(!id.isEmpty());

        QVERIFY(f.profiles->property("dirty").toBool());
        QCOMPARE(pageDirty.count(), 1);
        QVERIFY(f.app.isDirty());
        QVERIFY(f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("profiles"))));
        QVERIFY(f.rowActive(id));
        QVERIFY(f.store()->committedActiveId().isEmpty());
    }

    /// Activation stages the pointer: the page and the app are dirty, the
    /// row shows the profile as active, and nothing is written yet.
    void activate_marksUnsavedChanges()
    {
        Fixture f;
        const QString work = f.store()->createProfile(QStringLiteral("Work"), QString(), QString());
        const QString home = f.store()->createProfile(QStringLiteral("Home"), QString(), QString());
        f.app.applyAll();
        QCOMPARE(f.store()->committedActiveId(), home);
        QVERIFY(!f.profiles->property("dirty").toBool());
        QVERIFY(!f.app.isDirty());

        QSignalSpy pageDirty(f.profiles, &PhosphorControl::StagingDomain::dirtyChanged);
        QSignalSpy appDirty(&f.app, &PhosphorControl::ApplicationController::dirtyChanged);
        QVERIFY(f.store()->activateProfile(work));

        QVERIFY(f.profiles->property("dirty").toBool());
        QCOMPARE(pageDirty.count(), 1);
        QVERIFY(f.app.isDirty());
        QVERIFY(appDirty.count() >= 1);
        QVERIFY(f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("profiles"))));
        QVERIFY(f.rowActive(work));
        QVERIFY(!f.rowActive(home));
        QCOMPARE(f.store()->committedActiveId(), home);
    }

    /// Apply writes the pointer and clears the mark.
    void apply_commitsThePointer()
    {
        Fixture f;
        const QString id = f.store()->createProfile(QStringLiteral("Work"), QString(), QString());
        QVERIFY(f.store()->activateProfile(id));

        f.app.applyAll();

        QCOMPARE(f.store()->committedActiveId(), id);
        QVERIFY(!f.profiles->property("dirty").toBool());
        QVERIFY(!f.app.isDirty());
        QVERIFY(!f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("profiles"))));
        QVERIFY(f.rowActive(id));
    }

    /// Discard puts back the pointer that was saved and clears the mark.
    void discard_revertsThePointer()
    {
        Fixture f;
        const QString work = f.store()->createProfile(QStringLiteral("Work"), QString(), QString());
        const QString home = f.store()->createProfile(QStringLiteral("Home"), QString(), QString());
        QVERIFY(f.store()->activateProfile(work));
        f.app.applyAll();
        QCOMPARE(f.store()->committedActiveId(), work);

        QVERIFY(f.store()->activateProfile(home));
        QVERIFY(f.profiles->property("dirty").toBool());
        QVERIFY(f.rowActive(home));

        f.app.discardAll();

        QCOMPARE(f.store()->committedActiveId(), work);
        QVERIFY(!f.profiles->property("dirty").toBool());
        QVERIFY(!f.app.isDirty());
        QVERIFY(!f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("profiles"))));
        QVERIFY(f.rowActive(work));
        QVERIFY(!f.rowActive(home));
    }

    /// A staged pointer that goes back to the saved one is not a change.
    void activateSaved_isClean()
    {
        Fixture f;
        const QString work = f.store()->createProfile(QStringLiteral("Work"), QString(), QString());
        const QString home = f.store()->createProfile(QStringLiteral("Home"), QString(), QString());
        QVERIFY(f.store()->activateProfile(work));
        f.app.applyAll();

        QVERIFY(f.store()->activateProfile(home));
        QVERIFY(f.app.isDirty());
        QVERIFY(f.store()->activateProfile(work));
        QVERIFY(!f.profiles->property("dirty").toBool());
        QVERIFY(!f.app.isDirty());
    }

    /// Using a profile with zero rules when there are no saved rules does not
    /// mark the Rules page dirty. Using a profile that changes rules does.
    void activate_zeroRulesDoesNotDirtyRulesPage()
    {
        Fixture f;
        f.app.registerPage(f.rules, QString(), QStringLiteral("Rules"),
                           QUrl(QStringLiteral("qrc:/pages/rules/RulesPage.qml")));

        const QString work = f.store()->createProfile(QStringLiteral("Work"), QString(), QString());
        const QString home = f.store()->createProfile(QStringLiteral("Home"), QString(), QString());
        f.app.applyAll();
        QVERIFY(!f.app.isDirty());
        QVERIFY(!f.rules->isDirty());

        // Switching between two zero-rule profiles dirties Profiles only.
        QVERIFY(f.store()->activateProfile(work));
        QVERIFY(f.profiles->isDirty());
        QVERIFY(!f.rules->isDirty());
        QVERIFY(f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("profiles"))));
        QVERIFY(!f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("rules"))));

        // Adding a rule to a third profile and activating it DOES dirty Rules.
        QVariantMap rule = f.rules->newEmptyRule(QStringLiteral("application"));
        QVariantMap match = rule.value(QStringLiteral("match")).toMap();
        match[QStringLiteral("value")] = QStringLiteral("firefox");
        rule[QStringLiteral("match")] = match;
        rule[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
        QVERIFY(!f.rules->addRuleFromJson(rule).isEmpty());
        const QString withRule = f.store()->createProfile(QStringLiteral("WithRule"), QString(), QString());
        QVERIFY(!withRule.isEmpty());

        // Stage back to zero-rule profile: Rules returns clean (matches saved empty set).
        QVERIFY(f.store()->activateProfile(home));
        QVERIFY(!f.rules->isDirty());
        QVERIFY(!f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("rules"))));

        // Activating the profile that has a rule dirties Rules.
        QVERIFY(f.store()->activateProfile(withRule));
        QVERIFY(f.rules->isDirty());
        QVERIFY(f.app.dirtyPageIds().contains(scopedPageId(QStringLiteral("rules"))));
    }

    /// The page reads its store and its catalogs from the parts, and never
    /// reads them from settingsController.
    void page_readsItsParts()
    {
        const QString page = readSource("qml/pages/profiles/ProfilesPage.qml");
        QVERIFY(page.contains(QStringLiteral("root.controller.parts.profiles")));
        QVERIFY(page.contains(QStringLiteral("controller: root.controller")));
        QVERIFY(!page.contains(QStringLiteral("controller.bridge")));
        QVERIFY(page.contains(QStringLiteral("required property QtObject controller")));
        for (const char* read : {"parts.catalog.layouts", "parts.catalog.virtualDesktopNames", "parts.scope.screens",
                                 "parts.animations", "parts.decorations", "parts.overlays"}) {
            QVERIFY2(page.contains(QLatin1String(read)), read);
        }
        QVERIFY(!page.contains(QStringLiteral("settingsController")));
    }

    /// A host can open the config file in a folder other than the default
    /// one. The profiles then live beside that file, and the default folder
    /// gets none.
    void profiles_liveBesideTheConfigFileOfTheBackend()
    {
        IsolatedConfigGuard guard;
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString configPath = home.filePath(QStringLiteral("config.json"));
        QVERIFY(QFileInfo(configPath).absolutePath() != QFileInfo(ConfigDefaults::configFilePath()).absolutePath());
        const auto backend = createConfigBackend(configPath);
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        RuleController rules{scopedPageId(QStringLiteral("rules"))};
        ProfilePageController profiles(settings, rules);

        const QString id = profiles.bridge()->createProfile(QStringLiteral("Work"), QString(), QString());
        QVERIFY(!id.isEmpty());
        const QDir besideConfig(home.filePath(QFileInfo(ConfigDefaults::profilesDir()).fileName()));
        QVERIFY(besideConfig.exists());
        QVERIFY(!besideConfig.entryList({QStringLiteral("*.json")}, QDir::Files).isEmpty());
        QVERIFY(!QFileInfo::exists(ConfigDefaults::profilesDir()));
    }

    /// A ProfilePageController backed by a version-1 foreign host writes and
    /// activates version-1 profiles. A higher-version migration host in the same
    /// process does not block or migrate them.
    void profiles_foreignVersionOneHostUsesBackendSchemaVersion()
    {
        IsolatedConfigGuard guard;
        static bool s_migrateCalled = false;
        s_migrateCalled = false;

        const auto savedHost = configMigrationHost();
        const auto restoreHost = qScopeGuard([savedHost] {
            if (configMigrationHost().schemaVersion != savedHost.schemaVersion) {
                QTest::ignoreMessage(QtWarningMsg,
                                     QRegularExpression(QStringLiteral("installed after the schema version")));
            }
            setConfigMigrationHost(savedHost);
        });

        (void)configSchemaVersion();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("installed after the schema version")));
        ConfigMigrationHost host;
        host.schemaVersion = 12;
        host.oldestProfileVersion = 5;
        host.migrateProfile = [](QJsonObject&, bool) {
            s_migrateCalled = true;
            return false;
        };
        setConfigMigrationHost(host);

        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString configPath = home.filePath(QStringLiteral("config.json"));
        const auto backend = createConfigBackend(configPath, 1);
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(settings.configSchemaVersion(), 1);
        QVERIFY(!settings.usesConfigMigrationHost());

        RuleController rules{scopedPageId(QStringLiteral("rules"))};
        ProfilePageController profiles(settings, rules);

        settings.setShowOsd(false);
        const QString id = profiles.bridge()->createProfile(QStringLiteral("Foreign"), QString(), QString());
        QVERIFY(!id.isEmpty());
        QCOMPARE(profiles.bridge()->availableProfiles().size(), 1);

        // The saved profile file carries _version == 1 on disk.
        const QString profilesDir = ConfigDefaults::profilesDirBeside(configPath);
        const QString savedProfilePath =
            profilesDir + QLatin1Char('/') + QUuid(id).toString(QUuid::WithoutBraces) + QStringLiteral(".json");
        QFile savedFile(savedProfilePath);
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        const QJsonObject savedRoot = QJsonDocument::fromJson(savedFile.readAll()).object();
        savedFile.close();
        QCOMPARE(savedRoot.value(ConfigDefaults::versionKey()).toInt(), 1);

        // Revert live setting and activate the saved profile.
        settings.setShowOsd(true);
        QVERIFY(profiles.bridge()->activateProfile(id));
        QCOMPARE(settings.showOsd(), false);

        // A version-12 profile file is rejected without invoking migrateProfile.
        const QUuid foreignV12Id = QUuid::createUuid();
        const QString v12Path = home.filePath(QStringLiteral("v12-profile.json"));
        const QJsonObject v12Doc{
            {ConfigDefaults::versionKey(), 12},
            {QStringLiteral("id"), foreignV12Id.toString()},
            {QStringLiteral("name"), QStringLiteral("VersionTwelve")},
            {QStringLiteral("description"), QString()},
            {QStringLiteral("parent"), QJsonValue(QJsonValue::Null)},
            {QStringLiteral("config"), QJsonObject{}},
        };
        QFile v12File(v12Path);
        QVERIFY(v12File.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(v12File.write(QJsonDocument(v12Doc).toJson()) > 0);
        v12File.close();

        QVERIFY(profiles.bridge()->importProfile(v12Path).isEmpty());
        QVERIFY(!s_migrateCalled);
    }
};

QTEST_MAIN(TestProfilesPageStaging)
#include "test_profiles_page_staging.moc"
