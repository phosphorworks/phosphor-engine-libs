// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The `placement` module plugin as a host loads it: each page that its
// metadata declares is bound, a group or omitted.
// Built twice, once with a host without dynamic workspaces and with its own
// window decorations, whose module omits the workspaces pages and hides the
// cards of the window appearance.

#include "helpers/ModuleHarness.h"
#include "helpers/TestHost.h"
#include "qmlsource.h"

#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/SearchEntry.h>
#include <PhosphorControl/StagingDomain.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorSurface/SurfacePackLocation.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <memory>
#include <utility>

using PhosphorPlacementSettings::TestHelpers::ModuleHarness;

namespace {

/// The local id of @p id, which may be scoped.
QString local(const QString& id)
{
    const QString prefix = ModuleHarness::moduleId() + QLatin1Char(':');
    return id.startsWith(prefix) ? id.mid(prefix.size()) : id;
}

QSet<QString> localSet(const QStringList& ids)
{
    QSet<QString> out;
    for (const QString& id : ids) {
        out.insert(local(id));
    }
    return out;
}

QJsonObject sourceMetadata()
{
    QFile file(QStringLiteral(P_MODULE_METADATA));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool workspacesShown()
{
    return PhosphorEngineRuntime::placementSettingsHost().supportsDynamicWorkspaces;
}

} // namespace

/// Records the `settings` property of the object whose settingsChanged()
/// reaches record(), at each emit. The test links no copy of the library,
/// so it connects by the signature of the signal.
class SettingsRecorder : public QObject
{
    Q_OBJECT

public:
    QList<QObject*> values;

public Q_SLOTS:
    void record()
    {
        values.append(sender()->property("settings").value<QObject*>());
    }
};

class TestPlacementModule : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The General page of the decorations gets the answer of the host, so
    /// its cards for the plain window look show only where they work.
    void windowAppearance_getsTheAnswerOfTheHost()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QVariant answer =
            h.parts(QStringLiteral("window-appearance")).value(QStringLiteral("appliesWindowAppearance"));
        QCOMPARE(answer.typeId(), int(QMetaType::Bool));
        // The two builds of this test have the two answers.
        QCOMPARE(answer.toBool(), workspacesShown());
    }

    /// Each declared page is bound, a group, or omitted with the workspaces
    /// pages when the host has no dynamic workspaces. A group is never
    /// bound.
    void everyPage_isBoundGroupOrOmitted()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));

        const QSet<QString> declared = localSet(h.declaredPages());
        const QSet<QString> groups = localSet(h.groups());
        const QSet<QString> bound = localSet(h.host->boundPages(ModuleHarness::moduleId()));
        const QSet<QString> omitted = localSet(h.host->omittedPages(ModuleHarness::moduleId()));
        QCOMPARE(declared.size(), 46);

        for (const QString& id : declared) {
            const int kinds = int(bound.contains(id)) + int(groups.contains(id)) + int(omitted.contains(id));
            if (omitted.contains(id) && groups.contains(id)) {
                // An omitted group: the workspaces group itself.
                QCOMPARE(kinds, 2);
                QVERIFY2(!bound.contains(id), qPrintable(id));
                continue;
            }
            QVERIFY2(kinds == 1, qPrintable(id));
            if (bound.contains(id)) {
                QVERIFY2(h.controller(id) != nullptr, qPrintable(id));
                QCOMPARE(h.controller(id)->id(), ModuleHarness::scoped(id));
                QVERIFY2(h.qmlSource(id).scheme() == QLatin1String("qrc"), qPrintable(id));
                // Every page reads its controller and the application.
                QVERIFY2(h.app.registry()->entry(ModuleHarness::scoped(id)).passesContext, qPrintable(id));
            }
        }

        const QSet<QString> workspaces{QStringLiteral("workspaces")};
        if (workspacesShown()) {
            QVERIFY(omitted.isEmpty());
        } else {
            QCOMPARE(omitted, workspaces);
        }
    }

    /// The three library pages read seven parts of their page object
    /// (LayoutBrowserPage.qml), and the layout context menu reads library,
    /// scope and edits among them. Each one is there.
    void libraryPages_getEveryPartTheyRead()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        for (const QString& id : {QStringLiteral("snapping-layouts"), QStringLiteral("tiling-library"),
                                  QStringLiteral("scrolling-templates")}) {
            QObject* const page = h.controller(id);
            QVERIFY2(page, qPrintable(id));
            const QVariantMap parts = page->property("parts").toMap();
            for (const QString& part : {QStringLiteral("catalog"), QStringLiteral("library"),
                                        QStringLiteral("algorithms"), QStringLiteral("order"), QStringLiteral("scope"),
                                        QStringLiteral("edits"), QStringLiteral("assignments")}) {
                QVERIFY2(parts.value(part).value<QObject*>() != nullptr, qPrintable(id + QLatin1Char('.') + part));
            }
        }
    }

    /// The headless domains: the profiles controller attached to its page,
    /// the three shader domain controllers, and the session's domain.
    void domains_areRegistered()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        for (const char* name :
             {"PhosphorPlacementSettings::ProfilePageController", "PhosphorPlacementSettings::DecorationPageController",
              "PhosphorPlacementSettings::AnimationsPageController",
              "PhosphorPlacementSettings::OverlaysPageController",
              "PhosphorPlacementSettings::SettingsStagingDomain"}) {
            QVERIFY2(h.domain(name) != nullptr, name);
        }
        QCOMPARE(h.host->moduleDomains(ModuleHarness::moduleId()).size(), 5);
    }

    /// The metadata of the plugin is the source file: every page with its
    /// tree, and the static search entries.
    void metadata_matchesTheSource()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QJsonObject source = sourceMetadata();
        QVERIFY(!source.isEmpty());
        const auto metadata = h.host->metadata(ModuleHarness::moduleId());
        QVERIFY(metadata.has_value());
        QVERIFY(!metadata->version.isEmpty());
        QCOMPARE(metadata->version, QStringLiteral(P_PROJECT_VERSION));
        QCOMPARE(metadata->search.size(), source.value(QLatin1String("Search")).toArray().size());
        QCOMPARE(metadata->search.size(), 393);
        // Named extension points for tabs, sections, and the Focused card.
        QCOMPARE(metadata->extensionPoints.size(), 13);
        QSet<QString> extensionPointKeys;
        for (const PhosphorControl::ModuleExtensionPointMetadata& ep : metadata->extensionPoints) {
            extensionPointKeys.insert(ep.page + QLatin1Char('/') + ep.id);
            QCOMPARE(ep.version, 1);
        }
        const QSet<QString> expectedExtensionPoints{
            QStringLiteral("library/tabs"),
            QStringLiteral("screens/tabs"),
            QStringLiteral("workspaces/tabs"),
            QStringLiteral("workspaces/behavior"),
            QStringLiteral("rules/shell-surfaces"),
            QStringLiteral("shortcuts/tabs"),
            QStringLiteral("gestures/tabs"),
            QStringLiteral("gestures/touchpad"),
            QStringLiteral("compatibility/tabs"),
            QStringLiteral("compatibility/configuration"),
            QStringLiteral("animations-transitions/tabs"),
            QStringLiteral("animations-transitions/focused-event"),
            QStringLiteral("animations-motion/tabs"),
        };
        QCOMPARE(extensionPointKeys, expectedExtensionPoints);

        // Every top-level page/group declares both a Category and an Order.
        for (const PhosphorControl::ModulePageMetadata& page : metadata->pages) {
            if (page.parent.isEmpty()) {
                QVERIFY2(!page.category.isEmpty(), qPrintable(page.id));
                QVERIFY2(page.order > 0, qPrintable(page.id));
            }
        }

        // Legacy page aliases resolve cleanly to the new consolidated pages and anchors.
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("overview")), QStringLiteral("placement:screens"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:overview")), QStringLiteral("placement:screens"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("virtualscreens")),
                 QStringLiteral("placement:screens#virtualScreens"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("workspaces-behavior")),
                 QStringLiteral("placement:workspaces"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("workspaces-named")),
                 QStringLiteral("placement:workspaces#workspacesNamedList"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("workspaces-shortcuts")),
                 QStringLiteral("placement:shortcuts#workspaceVerbShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("snapping-ordering")),
                 QStringLiteral("placement:priority#snappingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("snapping-ordering#ordering")),
                 QStringLiteral("placement:priority#snappingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:snapping-ordering#ordering")),
                 QStringLiteral("placement:priority#snappingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("tiling-ordering")),
                 QStringLiteral("placement:priority#tilingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("tiling-ordering#ordering")),
                 QStringLiteral("placement:priority#tilingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:tiling-ordering#ordering")),
                 QStringLiteral("placement:priority#tilingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("scrolling-ordering")),
                 QStringLiteral("placement:priority#scrollingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("scrolling-ordering#ordering")),
                 QStringLiteral("placement:priority#scrollingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:scrolling-ordering#ordering")),
                 QStringLiteral("placement:priority#scrollingOrdering"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("snapping-shortcuts")),
                 QStringLiteral("placement:shortcuts#snappingQuickShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("snapping-shortcuts#quickShortcuts")),
                 QStringLiteral("placement:shortcuts#snappingQuickShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:snapping-shortcuts#quickShortcuts")),
                 QStringLiteral("placement:shortcuts#snappingQuickShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("tiling-shortcuts#quickShortcuts")),
                 QStringLiteral("placement:shortcuts#tilingQuickShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:tiling-shortcuts#quickShortcuts")),
                 QStringLiteral("placement:shortcuts#tilingQuickShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("scrolling-shortcuts#quickShortcuts")),
                 QStringLiteral("placement:shortcuts#scrollingQuickShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:scrolling-shortcuts#quickShortcuts")),
                 QStringLiteral("placement:shortcuts#scrollingQuickShortcuts"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement")), QStringLiteral("placement:general"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:placement")), QStringLiteral("placement:general"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("appearance")), QStringLiteral("placement:window-appearance"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:appearance")),
                 QStringLiteral("placement:window-appearance"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("snapping-config-cat")), QStringLiteral("placement:priority"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:snapping-config-cat")),
                 QStringLiteral("placement:priority"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("tiling-config-cat")), QStringLiteral("placement:priority"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:tiling-config-cat")),
                 QStringLiteral("placement:priority"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("scrolling-config-cat")),
                 QStringLiteral("placement:priority"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:scrolling-config-cat")),
                 QStringLiteral("placement:priority"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("general#shaderEffects")),
                 QStringLiteral("placement:shaders#shaderEffects"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:general#frameRate")),
                 QStringLiteral("placement:shaders#frameRate"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("general#resetDefaults")),
                 QStringLiteral("placement:compatibility#resetDefaults"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:general#resetDefaults")),
                 QStringLiteral("placement:compatibility#resetDefaults"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("editor")), QStringLiteral("placement:editor"));
        // Step 12: all 11 legacy animation pages resolve to the two tabbed pages.
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-windows")),
                 QStringLiteral("placement:animations-transitions"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:animations-windows")),
                 QStringLiteral("placement:animations-transitions"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-osds")),
                 QStringLiteral("placement:animations-transitions#osd.show"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-osds#osd.hide")),
                 QStringLiteral("placement:animations-transitions#osd.hide"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-overlays")),
                 QStringLiteral("placement:animations-transitions#popup.zoneSelector.show"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-desktops")),
                 QStringLiteral("placement:animations-transitions#desktop.switch"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-shell")),
                 QStringLiteral("placement:animations-transitions#shell.appletPopup.show"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-window-motion")),
                 QStringLiteral("placement:animations-motion"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-window-dragging")),
                 QStringLiteral("placement:animations-motion#window.movement.move"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-scrolling")),
                 QStringLiteral("placement:animations-motion#scrolling.view"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-side-panels")),
                 QStringLiteral("placement:animations-motion#panel.slideIn"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-widgets")),
                 QStringLiteral("placement:animations-motion#widget.hover"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("animations-editor")),
                 QStringLiteral("placement:animations-motion#editor.snapIn"));
        QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:animations-editor#editor.snapResize")),
                 QStringLiteral("placement:animations-motion#editor.snapResize"));
        // The seven pages that the Library page replaces, with and without the id of the module.
        const std::pair<const char*, const char*> libraryAddresses[] = {
            {"animations-library", "effectPacks"},
            {"animations-presets", "curves"},
            {"animations-presets#easingPresets", "curves"},
            {"animations-presets#springPresets", "springs"},
            {"animations-motionsets", "sets"},
            {"animations-motionsets#saveMotionSet", "saveSet"},
            {"animations-motionsets#importMotionSets", "importSet"},
            {"animations-motionsets#savedMotionSets", "sets"},
            {"animations-shaders", "effectPacks"},
            {"animations-shaders#userShaders", "effectPacks"},
            {"decorations-library", "decorationPacks"},
            {"decorations-sets", "sets"},
            {"decorations-sets#saveDecorationSet", "saveSet"},
            {"decorations-sets#importDecorationSets", "importSet"},
            {"decorations-sets#savedDecorationSets", "sets"},
            {"decorations-shaders", "decorationPacks"},
            {"decorations-shaders#userShaders", "decorationPacks"},
            {"overlays-library", "overlayPacks"},
            {"overlays-sets", "sets"},
            {"overlays-sets#saveOverlaySet", "saveSet"},
            {"overlays-sets#importOverlaySets", "importSet"},
            {"overlays-sets#savedOverlaySets", "sets"},
            {"overlays-shaders", "overlayPacks"},
            {"overlays-shaders#userShaders", "overlayPacks"},
        };
        for (const auto& [address, anchor] : libraryAddresses) {
            const QString target = QStringLiteral("placement:library#") + QLatin1String(anchor);
            QCOMPARE(h.host->resolvePageAlias(QLatin1String(address)), target);
            QCOMPARE(h.host->resolvePageAlias(QStringLiteral("placement:") + QLatin1String(address)), target);
        }
        QVERIFY(source.value(QLatin1String("SearchProviders")).toBool());
        QCOMPARE(h.host->searchProviders(ModuleHarness::moduleId()).size(), 5);
        // Without standalone mode modules, the fallback mode search provider
        // supplies the 30 legacy snapping/scrolling entries, and the workspace
        // shortcuts provider supplies 2 entries iff dynamic workspaces are
        // supported.
        int dynamicSectionOrSettingEntries = 0;
        bool hasWorkspaceVerbShortcuts = false;
        bool hasWorkspaceQuickShortcuts = false;
        for (const PhosphorControl::ISearchProvider* provider : h.host->searchProviders(ModuleHarness::moduleId())) {
            for (const PhosphorControl::SearchEntry& entry : provider->searchEntries()) {
                if (entry.kind == PhosphorControl::SearchEntry::Kind::Section
                    || entry.kind == PhosphorControl::SearchEntry::Kind::Setting) {
                    ++dynamicSectionOrSettingEntries;
                }
                if (entry.pageId == QLatin1String("placement:shortcuts")
                    && entry.anchor == QLatin1String("workspaceVerbShortcuts")) {
                    hasWorkspaceVerbShortcuts = true;
                }
                if (entry.pageId == QLatin1String("placement:shortcuts")
                    && entry.anchor == QLatin1String("workspaceQuickShortcuts")) {
                    hasWorkspaceQuickShortcuts = true;
                }
            }
        }
        QCOMPARE(hasWorkspaceVerbShortcuts, workspacesShown());
        QCOMPARE(hasWorkspaceQuickShortcuts, workspacesShown());
        QCOMPARE(dynamicSectionOrSettingEntries, workspacesShown() ? 32 : 30);
        for (const PhosphorControl::ModulePageMetadata& page : metadata->pages) {
            QVERIFY2(!page.icon.isEmpty(), qPrintable(page.id));
            if (page.group) {
                QVERIFY2(page.anchors.isEmpty(), qPrintable(page.id));
            }
        }
    }

    /// The hosts of one process load one root object, and each registers a
    /// composition of its own: two applications at once each get their own
    /// pages.
    void twoHosts_getTheirOwnPages()
    {
        ModuleHarness first;
        QVERIFY2(first.loaded, qPrintable(first.error));
        ModuleHarness second;
        QVERIFY2(second.loaded, qPrintable(second.error));
        PhosphorControl::PageController* a = first.controller(QStringLiteral("general"));
        PhosphorControl::PageController* b = second.controller(QStringLiteral("general"));
        QVERIFY(a != nullptr);
        QVERIFY(b != nullptr);
        QVERIFY(a != b);
    }

    /// The QML of the process reads the Settings of the newest application.
    /// When that application goes, it reads those of the one that is left
    /// again, and never none in between.
    void settings_goBackToTheApplicationLeft()
    {
        QQmlEngine engine;
        ModuleHarness first;
        QVERIFY2(first.loaded, qPrintable(first.error));
        QObject* context = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                              QStringLiteral("PlacementContext"));
        QVERIFY(context != nullptr);
        QObject* const firstSettings = context->property("settings").value<QObject*>();
        QVERIFY(firstSettings != nullptr);
        SettingsRecorder seen;
        {
            ModuleHarness second;
            QVERIFY2(second.loaded, qPrintable(second.error));
            QObject* const secondSettings = context->property("settings").value<QObject*>();
            QVERIFY(secondSettings != nullptr);
            QVERIFY(secondSettings != firstSettings);
            QVERIFY(QObject::connect(context, SIGNAL(settingsChanged()), &seen, SLOT(record())));
        }
        QVERIFY(!seen.values.isEmpty());
        QVERIFY2(!seen.values.contains(nullptr), "the QML read no Settings for a moment");
        QCOMPARE(seen.values.constLast(), firstSettings);
        QCOMPARE(context->property("settings").value<QObject*>(), firstSettings);
    }

    /// When an older application goes first, only its composition goes. The
    /// QML keeps the Settings of the newer one, and its pages stay bound.
    void settings_stayWithTheNewerApplication()
    {
        QQmlEngine engine;
        auto first = std::make_unique<ModuleHarness>();
        QVERIFY2(first->loaded, qPrintable(first->error));
        QObject* context = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                              QStringLiteral("PlacementContext"));
        QVERIFY(context != nullptr);
        const QPointer<QObject> firstSettings = context->property("settings").value<QObject*>();
        QVERIFY(!firstSettings.isNull());
        ModuleHarness second;
        QVERIFY2(second.loaded, qPrintable(second.error));
        QObject* const secondSettings = context->property("settings").value<QObject*>();
        QVERIFY(secondSettings != nullptr);
        QVERIFY(secondSettings != firstSettings);
        const QPointer<QObject> secondGeneral = second.controller(QStringLiteral("general"));
        QVERIFY(!secondGeneral.isNull());
        SettingsRecorder seen;
        QVERIFY(QObject::connect(context, SIGNAL(settingsChanged()), &seen, SLOT(record())));
        first.reset();
        QVERIFY2(firstSettings.isNull(), "the composition of the older application stayed");
        QVERIFY(seen.values.isEmpty());
        QCOMPARE(context->property("settings").value<QObject*>(), secondSettings);
        QCOMPARE(second.controller(QStringLiteral("general")), secondGeneral.data());
    }

    /// The host gets each Settings that the module makes, the one that the
    /// QML of the pages reads, so that it can bind to it what follows the
    /// settings in its own process (the animation profiles of a preview).
    void settingsCreated_reachesTheHost()
    {
        PhosphorPlacementSettings::TestHost::clearCreatedSettings();
        QQmlEngine engine;
        {
            ModuleHarness harness;
            QVERIFY2(harness.loaded, qPrintable(harness.error));
            QObject* context = engine.singletonInstance<QObject*>(QStringLiteral("org.phosphor.placementsettings"),
                                                                  QStringLiteral("PlacementContext"));
            QVERIFY(context != nullptr);
            const QList<QPointer<QObject>> created = PhosphorPlacementSettings::TestHost::createdSettings();
            QCOMPARE(created.size(), 1);
            QVERIFY(!created.constFirst().isNull());
            QCOMPARE(created.constFirst().data(), context->property("settings").value<QObject*>());
        }
        const QList<QPointer<QObject>> created = PhosphorPlacementSettings::TestHost::createdSettings();
        QCOMPARE(created.size(), 1);
        QVERIFY2(created.constFirst().isNull(), "the Settings outlived its composition");
    }

    /// The actions that write files at once and not with a save reach the
    /// application, so that a host can tell its program to read the files.
    void writesOutsideASave_reachTheApplication()
    {
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        const QVariantMap general = h.parts(QStringLiteral("general"));
        auto* edits = general.value(QStringLiteral("edits")).value<QObject*>();
        auto* transfer = general.value(QStringLiteral("transfer")).value<QObject*>();
        auto* library = h.parts(QStringLiteral("tiling-library")).value(QStringLiteral("library")).value<QObject*>();
        QVERIFY(edits != nullptr);
        QVERIFY(transfer != nullptr);
        QVERIFY(library != nullptr);
        QSignalSpy written(&h.app, &PhosphorControl::ApplicationController::filesWritten);

        QVERIFY(QMetaObject::invokeMethod(edits, "resetAll"));
        QCOMPARE(written.count(), 1);

        // An export writes no file of the settings.
        const QString file = h.root.filePath(QStringLiteral("export.json"));
        bool ok = false;
        QVERIFY(QMetaObject::invokeMethod(transfer, "exportAll", Q_RETURN_ARG(bool, ok), Q_ARG(QString, file)));
        QVERIFY(ok);
        QCOMPARE(written.count(), 1);
        QVERIFY(QMetaObject::invokeMethod(transfer, "importAll", Q_RETURN_ARG(bool, ok), Q_ARG(QString, file)));
        QVERIFY(ok);
        QCOMPARE(written.count(), 2);

        QFile script(h.root.filePath(QStringLiteral("files-written.luau")));
        QVERIFY(script.open(QIODevice::WriteOnly));
        QVERIFY(script.write("return nil\n") > 0);
        script.close();
        QVERIFY(QMetaObject::invokeMethod(library, "importAlgorithm", Q_RETURN_ARG(bool, ok),
                                          Q_ARG(QString, script.fileName())));
        QVERIFY(ok);
        QCOMPARE(written.count(), 3);

        // No engine is on the bus of the test, so the store writes the file.
        QVERIFY(QMetaObject::invokeMethod(library, "setHidden", Q_ARG(QString, QStringLiteral("autotile:bsp")),
                                          Q_ARG(bool, true)));
        QCOMPARE(written.count(), 4);

        // The rules page writes outside a save when the user overwrites the
        // rules of another process.
        auto* rules = h.controller(QStringLiteral("rules"));
        QVERIFY(rules != nullptr);
        QVariantMap rule;
        QVERIFY(QMetaObject::invokeMethod(rules, "newEmptyRule", Q_RETURN_ARG(QVariantMap, rule),
                                          Q_ARG(QString, QStringLiteral("application"))));
        QVariantMap match = rule.value(QStringLiteral("match")).toMap();
        match.insert(QStringLiteral("value"), QStringLiteral("some-app"));
        rule.insert(QStringLiteral("match"), match);
        rule.insert(QStringLiteral("actions"),
                    QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}});
        QString id;
        QVERIFY(
            QMetaObject::invokeMethod(rules, "addRuleFromJson", Q_RETURN_ARG(QString, id), Q_ARG(QVariantMap, rule)));
        QVERIFY(!id.isEmpty());
        QCOMPARE(written.count(), 4);
        QVERIFY(QMetaObject::invokeMethod(rules, "asyncCommit", Q_ARG(bool, true)));
        QCOMPARE(written.count(), 5);
    }

    /// A host that set no data subdirectory for the surface packs gets the
    /// shared one, and no XDG data directory becomes a pack folder.
    void unsetSurfacePackSubdir_usesTheSharedFolder()
    {
        ModuleHarness::applyHostDefaults();
        const QString subdir = PhosphorSurfaceShaders::surfacePackDataSubdir();
        QVERIFY(!subdir.isEmpty());
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(QString());
        const auto restore = qScopeGuard([&subdir] {
            PhosphorSurfaceShaders::setSurfacePackDataSubdir(subdir);
        });
        QTest::failOnWarning(QRegularExpression(QStringLiteral("forbidden root")));
        ModuleHarness h;
        QVERIFY2(h.loaded, qPrintable(h.error));
        QCOMPARE(PhosphorSurfaceShaders::surfacePackDataSubdir(),
                 PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/surface")));
    }

    /// Every QML and JS file under qml/ uses Phosphor.Design, Phosphor.Settings,
    /// and Phosphor.Style only, with zero legacy Kirigami, QtQuick.Controls,
    /// Phosphor.Components, PhosphorMotionAnimation, or legacy org.phosphor.control
    /// QML widget references.
    void qmlSources_haveZeroLegacyImportsAcrossEntireTree()
    {
        const QString root = QStringLiteral(P_MODULE_QML_DIR);
        const QDir rootDir(root);
        static const QRegularExpression forbidden(QStringLiteral(
            R"(org\.kde\.kirigami|\bKirigami\.|QtQuick\.Controls|Phosphor\.Components|PhosphorMotionAnimation|\b(?:SettingsCard|SettingsRow|SettingsSwitch|SettingsSpinBox|SettingsSlider|SettingsTextField|SettingsPathField|SettingsTimeField|SettingsCheckList|SettingsListEditor|SettingsReorderList|SettingsShortcutField|SettingsButtonGroup|SettingsSeparator|WideComboBox|ExpandChevron|ExtensionFrame|ModulePage)\b)"));
        static const QRegularExpression qualifiedControl(QStringLiteral(R"(\bPhosphorControl\.(\w+))"));

        QStringList violations;
        int filesChecked = 0;
        QDirIterator it(root, {QStringLiteral("*.qml"), QStringLiteral("*.js")}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString raw = PlacementTest::readFile(path);
            QVERIFY2(!raw.isEmpty(), qPrintable(path));
            ++filesChecked;

            const QString code = PlacementTest::stripComments(raw);
            const QRegularExpressionMatch match = forbidden.match(code);
            if (match.hasMatch()) {
                violations.append(rootDir.relativeFilePath(path) + QStringLiteral(": ") + match.captured(0));
            }
            auto qit = qualifiedControl.globalMatch(code);
            while (qit.hasNext()) {
                const QRegularExpressionMatch qm = qit.next();
                if (qm.captured(1) != QLatin1String("ApplicationController")) {
                    violations.append(rootDir.relativeFilePath(path) + QStringLiteral(": ") + qm.captured(0));
                }
            }
        }
        QVERIFY2(filesChecked > 160,
                 qPrintable(QStringLiteral("expected > 160 QML/JS files, checked %1").arg(filesChecked)));
        QVERIFY2(violations.isEmpty(), qPrintable(violations.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementModule)
#include "test_placement_module.moc"
