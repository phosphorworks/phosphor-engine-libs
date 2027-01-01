// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The pages of the `placement` module plugin as a host loads them: each page
// is bound with the parts that its QML reads. This test is a process of its
// own, so that nothing registers the QML types of the library before the
// plugin registers its copy.

#include "helpers/ModuleHarness.h"
#include "helpers/ModulePageLists.h"
#include "qmlsource.h"

#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/StagingDomain.h>

#include <QSet>
#include <QTest>

using PhosphorPlacementSettings::TestHelpers::moduleAnimationControllerPages;
using PhosphorPlacementSettings::TestHelpers::moduleChildrenOf;
using PhosphorPlacementSettings::TestHelpers::moduleDecorationSurfacePages;
using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

QString readSource(const QString& path)
{
    return PlacementTest::readModuleFile(path);
}

QObject* partOf(const QVariantMap& parts, const char* name)
{
    return parts.value(QLatin1String(name)).value<QObject*>();
}

/// Create a profile named @p name through the profile store @p store, and
/// return its id.
QString createProfile(QObject* store, const QString& name)
{
    QString id;
    QMetaObject::invokeMethod(store, "createProfile", Q_RETURN_ARG(QString, id), Q_ARG(QString, name),
                              Q_ARG(QString, QString()), Q_ARG(QString, QString()));
    return id;
}

} // namespace

class TestPlacementModulePages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The module declares and binds each page of the animation controller
    /// list, with the animations controller and the presets as its parts.
    void animationPages_areBoundWithTheirParts()
    {
        const QStringList animPages = moduleAnimationControllerPages();
        QCOMPARE(animPages.size(), 3);
        QVERIFY(animPages.contains(QStringLiteral("animations-transitions")));
        QVERIFY(animPages.contains(QStringLiteral("animations-motion")));
        QVERIFY(animPages.contains(QStringLiteral("animations-presets")));
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QStringList declared = h.declaredPages();
        QStringList undeclared;
        for (const QString& id : moduleAnimationControllerPages()) {
            if (!declared.contains(id)) {
                undeclared << id;
                continue;
            }
            QVERIFY2(h.controller(id) != nullptr, qPrintable(id));
            const QVariantMap parts = h.parts(id);
            QVERIFY2(partOf(parts, "shaders") != nullptr, qPrintable(id));
            QVERIFY2(partOf(parts, "presets") != nullptr, qPrintable(id));
            const QString file = h.qmlFile(id);
            QVERIFY2(file.startsWith(QLatin1String("qml/pages/animations/")), qPrintable(id));
            // Each page reaches the controller through the ConfigPage.
            const QString text = readSource(file);
            QVERIFY2(!text.isEmpty(), qPrintable(file));
            QVERIFY2(!text.contains(QLatin1String("settingsController")), qPrintable(file));
        }
        QCOMPARE(undeclared, QStringList());
    }

    /// The module declares and binds each child of the decoration surface
    /// group, with the decoration controller and the two preset stores as
    /// its parts.
    void decorationSurfacePages_areBoundWithTheirParts()
    {
        QVERIFY(!moduleDecorationSurfacePages().isEmpty());
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QStringList declared = h.declaredPages();
        QStringList undeclared;
        for (const QString& id : moduleDecorationSurfacePages()) {
            if (!declared.contains(id)) {
                undeclared << id;
                continue;
            }
            QVERIFY2(h.controller(id) != nullptr, qPrintable(id));
            const QVariantMap parts = h.parts(id);
            for (const char* name : {"shaders", "presets", "pointerPresets"}) {
                QVERIFY2(partOf(parts, name) != nullptr, qPrintable(id + QLatin1Char(' ') + QLatin1String(name)));
            }
            const QString file = h.qmlFile(id);
            QVERIFY2(file.startsWith(QLatin1String("qml/pages/decoration/")), qPrintable(id));
            const QString text = readSource(file);
            QVERIFY2(!text.isEmpty(), qPrintable(file));
            QVERIFY2(!text.contains(QLatin1String("settingsController")), qPrintable(file));
        }
        QCOMPARE(undeclared, QStringList());
    }

    /// The module binds the three library pages over one library and one
    /// algorithm list, each with the order of its mode.
    void libraryPages_shareTheLibrary()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QSet<QObject*> orders;
        QObject* library = nullptr;
        for (const char* id : {"snapping-layouts", "tiling-library", "scrolling-templates"}) {
            const QVariantMap parts = h.parts(QLatin1String(id));
            for (const char* name : {"catalog", "library", "algorithms", "order"}) {
                QVERIFY2(partOf(parts, name) != nullptr, name);
            }
            QObject* own = partOf(parts, "library");
            QVERIFY(library == nullptr || library == own);
            library = own;
            orders.insert(partOf(parts, "order"));
            QVERIFY(h.app.registry()->entry(ModuleHarness::scoped(QLatin1String(id))).passesContext);
        }
        QCOMPARE(orders.size(), 3);
        QCOMPARE(library->metaObject()->className(), "PhosphorPlacementSettings::LayoutLibrary");
    }

    /// The module binds the Screens page with its four parts, the screen
    /// assignments and virtual screens staging among them.
    void screensPage_hasItsParts()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QVERIFY(h.controller(QStringLiteral("screens")) != nullptr);
        QCOMPARE(h.qmlFile(QStringLiteral("screens")), QStringLiteral("qml/pages/screens/ScreensPage.qml"));
        const QVariantMap parts = h.parts(QStringLiteral("screens"));
        for (const char* part : {"scope", "catalog", "assignments", "virtualScreens"}) {
            QVERIFY2(partOf(parts, part) != nullptr, part);
        }
        QCOMPARE(partOf(parts, "assignments")->metaObject()->className(),
                 "PhosphorPlacementSettings::ScreenAssignments");
        QCOMPARE(partOf(parts, "virtualScreens")->metaObject()->className(),
                 "PhosphorPlacementSettings::VirtualScreenStaging");
    }

    /// The module registers the profiles staging controller as a domain,
    /// attaches it to the Profiles page, and gives the page the parts that
    /// its diff reads.
    void profilesPage_hasTheStagingDomain()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        PhosphorControl::StagingDomain* profiles = h.domain("PhosphorPlacementSettings::ProfilePageController");
        QVERIFY(profiles != nullptr);
        QVERIFY(h.controller(QStringLiteral("profiles")) != nullptr);
        const QVariantMap parts = h.parts(QStringLiteral("profiles"));
        for (const char* part : {"profiles", "catalog", "scope", "animations", "decorations", "overlays", "dirty"}) {
            QVERIFY2(partOf(parts, part) != nullptr, part);
        }
        QCOMPARE(partOf(parts, "profiles"), profiles->property("bridge").value<QObject*>());
    }

    /// A staged profile switch marks the Profiles page dirty and sets the
    /// footer message of the window. Discard clears both.
    void profilesPage_footerFollowsTheStagedSwitch()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QObject* store = partOf(h.parts(QStringLiteral("profiles")), "profiles");
        QVERIFY(store != nullptr);
        const QString work = createProfile(store, QStringLiteral("Work"));
        QVERIFY(!work.isEmpty());
        QVERIFY(!createProfile(store, QStringLiteral("Home")).isEmpty());
        h.app.applyAll();
        QTRY_VERIFY(!h.app.isDirty());
        QVERIFY(h.app.unsavedChangesMessage().isEmpty());

        bool activated = false;
        QVERIFY(
            QMetaObject::invokeMethod(store, "activateProfile", Q_RETURN_ARG(bool, activated), Q_ARG(QString, work)));
        QVERIFY(activated);
        QTRY_VERIFY(h.app.dirtyPageIds().contains(ModuleHarness::scoped(QStringLiteral("profiles"))));
        QVERIFY(!h.app.dirtyPageIds().contains(ModuleHarness::scoped(QStringLiteral("rules"))));
        QTRY_VERIFY(h.app.unsavedChangesMessage().contains(QLatin1String("Work")));

        h.app.discardAll();
        QTRY_VERIFY(!h.app.dirtyPageIds().contains(ModuleHarness::scoped(QStringLiteral("profiles"))));
        QVERIFY(!h.app.isDirty());
        QTRY_VERIFY(h.app.unsavedChangesMessage().isEmpty());
    }

    /// The module binds RuleController as the Rules page, with every part of
    /// the rule editor.
    void rulesPage_hasEveryPart()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        PhosphorControl::PageController* rules = h.controller(QStringLiteral("rules"));
        QVERIFY(rules != nullptr);
        QCOMPARE(rules->metaObject()->className(), "PhosphorPlacementSettings::RuleController");
        QCOMPARE(h.qmlFile(QStringLiteral("rules")), QStringLiteral("qml/pages/rules/RulesPage.qml"));
        QVERIFY(h.app.registry()->entry(ModuleHarness::scoped(QStringLiteral("rules"))).passesContext);
        const QVariantMap parts = h.parts(QStringLiteral("rules"));
        for (const char* name :
             {"catalog", "scope", "assignments", "workspaces", "animationPresets", "overlayPresets", "surfacePresets",
              "animations", "overlays", "decorations", "tuning", "runningWindows"}) {
            QVERIFY2(partOf(parts, name) != nullptr, name);
        }
        QCOMPARE(parts.size(), 12);
    }
};

QTEST_MAIN(TestPlacementModulePages)
#include "test_placement_module_pages.moc"
