// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end tests for the standalone `placement-snapping` control module:
//   * Zero-Kirigami and zero-PhosphorMotionAnimation QML contract
//   * Standalone load via ModuleHost (pages, toggle, search, Apply/Discard/Reset,
//     layout CRUD, config preservation for uninstalled modes)
//   * Coexistence with `placement.so` in the same ApplicationController (shared
//     Settings, omitted superseded pages, no duplicate snapping toggle)
//   * Offscreen software rendering of SnappingGeneralPage and SnappingLayoutsPage
//     in dark and light themes (optional screenshot export via PHASE5A_SHOT_DIR)

#include "helpers/PluralFormsTranslator.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/ModuleHost.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/PageToggle.h>
#include <PhosphorControl/SearchController.h>
#include <PhosphorControl/SearchEntry.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRegistry/PluginCatalog.h>
#include <PhosphorSurface/SurfacePackLocation.h>

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlPropertyMap>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <memory>
#include <mutex>
#include <unistd.h>

#ifndef P_SNAPPING_MODULE_PLUGIN
#error "P_SNAPPING_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_PLUGIN
#error "P_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_STAGING_DIR
#error "P_MODULE_STAGING_DIR must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_SNAPPING_MODULE_QML_DIR
#error "P_SNAPPING_MODULE_QML_DIR must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_ENGINE_DATA_DIR
#error "P_ENGINE_DATA_DIR must be defined by tests/CMakeLists.txt"
#endif

namespace {

void ensureHostDefaults()
{
    static std::once_flag once;
    std::call_once(once, [] {
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(
            PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/surface")));
    });
}

QString stagingTemplate(const QString& name)
{
    QDir().mkpath(QStringLiteral(P_MODULE_STAGING_DIR));
    return QStringLiteral(P_MODULE_STAGING_DIR) + QLatin1Char('/') + name + QLatin1Char('-')
        + QString::number(QCoreApplication::applicationPid()) + QStringLiteral("-XXXXXX");
}

bool stagePlugin(const QString& sourcePath, const QString& targetPath)
{
    if (::link(QFile::encodeName(sourcePath).constData(), QFile::encodeName(targetPath).constData()) == 0) {
        return true;
    }
    return QFile::copy(sourcePath, targetPath);
}

QString stagedSnappingOnlyDir()
{
    static QTemporaryDir dir(stagingTemplate(QStringLiteral("snapping-only")));
    static const QString out = [] {
        if (!dir.isValid()) {
            return QString();
        }
        const QString controlDir = dir.filePath(QStringLiteral("control"));
        if (!QDir().mkpath(controlDir)) {
            return QString();
        }
        if (!stagePlugin(QStringLiteral(P_SNAPPING_MODULE_PLUGIN),
                         controlDir + QStringLiteral("/placement-snapping.so"))) {
            return QString();
        }
        return controlDir;
    }();
    return out;
}

QString stagedCoexistenceDir()
{
    static QTemporaryDir dir(stagingTemplate(QStringLiteral("snapping-coexist")));
    static const QString out = [] {
        if (!dir.isValid()) {
            return QString();
        }
        const QString controlDir = dir.filePath(QStringLiteral("control"));
        if (!QDir().mkpath(controlDir)) {
            return QString();
        }
        if (!stagePlugin(QStringLiteral(P_MODULE_PLUGIN), controlDir + QStringLiteral("/placement.so"))) {
            return QString();
        }
        if (!stagePlugin(QStringLiteral(P_SNAPPING_MODULE_PLUGIN),
                         controlDir + QStringLiteral("/placement-snapping.so"))) {
            return QString();
        }
        return controlDir;
    }();
    return out;
}

bool imageHasVisualVariance(const QImage& img)
{
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) {
        return false;
    }
    QSet<QRgb> distinct;
    const int stepX = qMax(1, img.width() / 40);
    const int stepY = qMax(1, img.height() / 40);
    for (int y = 0; y < img.height(); y += stepY) {
        for (int x = 0; x < img.width(); x += stepX) {
            distinct.insert(img.pixel(x, y));
            if (distinct.size() >= 12) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

class TestPlacementSnappingModule : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_xdgDataDir;
    QByteArray m_savedXdgDataDirs;
    bool m_hadXdgDataDirs = false;

private Q_SLOTS:
    void initTestCase()
    {
        ensureHostDefaults();
        QQuickStyle::setStyle(QStringLiteral("Phosphor.Style"));

        // Expose bundled data/layouts through XDG_DATA_DIRS so LayoutRegistry
        // finds the real bundled snapping layouts during tests and screenshots.
        m_xdgDataDir = std::make_unique<QTemporaryDir>(stagingTemplate(QStringLiteral("xdg-data")));
        QVERIFY(m_xdgDataDir->isValid());
        const QString dataLinkRoot = m_xdgDataDir->path();
        const QString suiteDir = dataLinkRoot + QStringLiteral("/phosphor-works");
        QVERIFY(QDir().mkpath(suiteDir));
        const QString layoutsTarget = suiteDir + QStringLiteral("/layouts");
        const QString srcLayouts = QStringLiteral(P_ENGINE_DATA_DIR) + QStringLiteral("/layouts");
        if (QDir(srcLayouts).exists()) {
            QVERIFY(QDir().mkpath(layoutsTarget));
            QDirIterator it(srcLayouts, {QStringLiteral("*.json")}, QDir::Files);
            while (it.hasNext()) {
                const QString file = it.next();
                QVERIFY(QFile::copy(file, layoutsTarget + QLatin1Char('/') + QFileInfo(file).fileName()));
            }
        }
        m_hadXdgDataDirs = qEnvironmentVariableIsSet("XDG_DATA_DIRS");
        m_savedXdgDataDirs = qgetenv("XDG_DATA_DIRS");
        QByteArray updated = dataLinkRoot.toUtf8();
        if (m_savedXdgDataDirs.isEmpty()) {
            updated.append(":/usr/local/share:/usr/share");
        } else {
            updated.append(':');
            updated.append(m_savedXdgDataDirs);
        }
        qputenv("XDG_DATA_DIRS", updated);
    }

    void cleanupTestCase()
    {
        if (m_hadXdgDataDirs) {
            qputenv("XDG_DATA_DIRS", m_savedXdgDataDirs);
        } else {
            qunsetenv("XDG_DATA_DIRS");
        }
        m_xdgDataDir.reset();
    }

    void zeroKirigamiContract()
    {
        const QString qmlDir = QStringLiteral(P_SNAPPING_MODULE_QML_DIR);
        QVERIFY2(QDir(qmlDir).exists(), qPrintable(qmlDir));

        int fileCount = 0;
        QDirIterator it(qmlDir, {QStringLiteral("*.qml")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            ++fileCount;
            QFile file(path);
            QVERIFY2(file.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(path));
            const QString content = QString::fromUtf8(file.readAll());
            QVERIFY2(!content.contains(QLatin1String("org.kde.kirigami")), qPrintable(path));
            QVERIFY2(!content.contains(QLatin1String("Kirigami.")), qPrintable(path));
            QVERIFY2(!content.contains(QLatin1String("PhosphorMotionAnimation")), qPrintable(path));
        }
        QVERIFY2(fileCount >= 3, "Expected SnappingGeneralPage, SnappingLayoutsPage, and SnappingTriggerEditor");
    }

    void standalone_loadsPagesSearchAndStaging()
    {
        const QString modulesDir = stagedSnappingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("standalone")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));

        // Seed config.json with keys for uninstalled modes ("monocle" and "tiling")
        // to prove saving Snapping never deletes or resets keys of other modes.
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
        {
            QFile seed(configPath);
            QVERIFY(seed.open(QIODevice::WriteOnly | QIODevice::Truncate));
            seed.write(R"({
                "Placement": { "EnabledModes": { "monocle": false } },
                "Tiling": { "Enabled": true, "Algorithm": { "MasterCount": 3 } }
            })");
        }

        PhosphorControl::ApplicationController app;
        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));

        // Verify metadata and registered pages.
        const auto meta = host.metadata(QStringLiteral("placement-snapping"));
        QVERIFY(meta.has_value());
        QCOMPARE(meta->id, QStringLiteral("placement-snapping"));
        QVERIFY(!meta->version.isEmpty());
        QCOMPARE(meta->version, QStringLiteral(P_PROJECT_VERSION));

        auto* general = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-snapping:snapping-general")));
        auto* layouts = app.registry()->controller(QStringLiteral("placement-snapping:snapping-layouts"));
        QVERIFY(general != nullptr);
        QVERIFY(layouts != nullptr);

        // Verify the Enable Snapping sidebar toggle is registered on the snapping group.
        PhosphorControl::PageToggle* toggle = app.pageToggle(QStringLiteral("placement-snapping:snapping"));
        QVERIFY(toggle != nullptr);
        QCOMPARE(toggle->accessibleName(), QStringLiteral("Enable Snapping"));

        // Verify staged edit -> Discard -> edit -> Apply -> Reset workflow.
        QVERIFY(!general->isDirty());
        const int origThreshold = general->values()->value(QStringLiteral("adjacentThreshold")).toInt();
        const int nextThreshold = origThreshold == 45 ? 80 : 45;
        general->values()->setProperty("adjacentThreshold", nextThreshold);
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());

        bool modifiedFromDefault = false;
        QVERIFY(QMetaObject::invokeMethod(general, "isModifiedFromDefault", Q_RETURN_ARG(bool, modifiedFromDefault),
                                          Q_ARG(QString, QStringLiteral("adjacentThreshold"))));
        QVERIFY(modifiedFromDefault);

        // Discard restores the baseline value and clears dirty state.
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QCOMPARE(general->values()->value(QStringLiteral("adjacentThreshold")).toInt(), origThreshold);

        // Edit and Apply persists to disk while preserving uninstalled mode keys.
        general->values()->setProperty("adjacentThreshold", nextThreshold);
        general->values()->setProperty("zoneSpan", true);
        general->values()->setProperty("zoneSpanToggleMode", true);
        general->values()->setProperty("snapAssist", false);
        general->values()->setProperty("snapAssistEnabled", false);
        general->values()->setProperty("showZonesOnAllMonitors", true);
        general->values()->setProperty("filterByAspectRatio", false);
        QVERIFY(app.isDirty());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        {
            QFile saved(configPath);
            QVERIFY(saved.open(QIODevice::ReadOnly));
            const QJsonObject doc = QJsonDocument::fromJson(saved.readAll()).object();
            QCOMPARE(doc.value(QStringLiteral("Snapping"))
                         .toObject()
                         .value(QStringLiteral("Gaps"))
                         .toObject()
                         .value(QStringLiteral("AdjacentThreshold"))
                         .toInt(),
                     nextThreshold);
            // Uninstalled mode keys stay intact.
            QCOMPARE(doc.value(QStringLiteral("Placement"))
                         .toObject()
                         .value(QStringLiteral("EnabledModes"))
                         .toObject()
                         .value(QStringLiteral("monocle"))
                         .toBool(true),
                     false);
            QCOMPARE(doc.value(QStringLiteral("Tiling"))
                         .toObject()
                         .value(QStringLiteral("Algorithm"))
                         .toObject()
                         .value(QStringLiteral("MasterCount"))
                         .toInt(),
                     3);
        }

        // Reset to defaults resets visible settings while keeping snappingEnabled intact.
        toggle->requestChecked(false);
        QTRY_VERIFY(!toggle->isChecked());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        general->resetToDefaults();
        QCOMPARE(general->values()->value(QStringLiteral("snappingEnabled")).toBool(), false);
        QCOMPARE(general->values()->value(QStringLiteral("zoneSpanToggleMode")).toBool(), false);

        // Layouts CRUD + dynamic search entries.
        const QVariantList initialLayouts = layouts->property("layouts").toList();
        QVERIFY2(!initialLayouts.isEmpty(), "Expected bundled snapping layouts to load");

        QString createdId;
        QVERIFY(QMetaObject::invokeMethod(layouts, "createLayout", Q_RETURN_ARG(QString, createdId),
                                          Q_ARG(QString, QStringLiteral("Studio Split")),
                                          Q_ARG(QString, QStringLiteral("priority"))));
        QVERIFY(!createdId.isEmpty());

        QString dupId;
        QVERIFY(QMetaObject::invokeMethod(layouts, "duplicateLayout", Q_RETURN_ARG(QString, dupId),
                                          Q_ARG(QString, createdId)));
        QVERIFY(!dupId.isEmpty());
        QVERIFY(dupId != createdId);

        // Export and re-import round-trip.
        const QString exportPath = root.filePath(QStringLiteral("exported.json"));
        bool exported = false;
        QVERIFY(QMetaObject::invokeMethod(layouts, "exportLayout", Q_RETURN_ARG(bool, exported),
                                          Q_ARG(QString, createdId), Q_ARG(QString, exportPath)));
        QVERIFY(exported);
        QVERIFY(QFile::exists(exportPath));

        bool imported = false;
        QVERIFY(QMetaObject::invokeMethod(layouts, "importLayout", Q_RETURN_ARG(bool, imported),
                                          Q_ARG(QString, exportPath)));
        QVERIFY(imported);

        // Delete created user layout.
        bool deleted = false;
        QVERIFY(QMetaObject::invokeMethod(layouts, "deleteLayout", Q_RETURN_ARG(bool, deleted), Q_ARG(QString, dupId)));
        QVERIFY(deleted);

        // createLayout("blank") creates a 1-zone layout persisted to disk and survives refresh().
        QString blankId;
        QVERIFY(QMetaObject::invokeMethod(layouts, "createLayout", Q_RETURN_ARG(QString, blankId),
                                          Q_ARG(QString, QStringLiteral("Blank Canvas")),
                                          Q_ARG(QString, QStringLiteral("blank"))));
        QVERIFY(!blankId.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(layouts, "refresh"));
        const QVariantList refreshed = layouts->property("layouts").toList();
        bool foundBlank = false;
        for (const QVariant& item : refreshed) {
            const QVariantMap map = item.toMap();
            if (map.value(QStringLiteral("id")).toString() == blankId) {
                foundBlank = true;
                QVERIFY(map.value(QStringLiteral("zoneCount")).toInt() >= 1);
                break;
            }
        }
        QVERIFY2(foundBlank, "Blank layout must persist on disk and survive refresh()");

        // Non-local URLs and relative traversal paths are rejected by import/export.
        bool badImport = true;
        QVERIFY(QMetaObject::invokeMethod(layouts, "importLayout", Q_RETURN_ARG(bool, badImport),
                                          Q_ARG(QString, QStringLiteral("https://example.com/layout.json"))));
        QVERIFY(!badImport);
        bool badExport = true;
        QVERIFY(QMetaObject::invokeMethod(layouts, "exportLayout", Q_RETURN_ARG(bool, badExport),
                                          Q_ARG(QString, blankId), Q_ARG(QString, QStringLiteral("../escape.json"))));
        QVERIFY(!badExport);

        // Trigger validation: reject non-trigger anchors, negative mouseButton, LeftButton, and invalid bits.
        const QVariant origThresholdVal = general->values()->value(QStringLiteral("adjacentThreshold"));
        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("adjacentThreshold")),
                                          Q_ARG(int, 0), Q_ARG(int, static_cast<int>(Qt::ControlModifier)),
                                          Q_ARG(int, 0)));
        QCOMPARE(general->values()->value(QStringLiteral("adjacentThreshold")), origThresholdVal);

        const QVariant origSpanTriggers = general->values()->value(QStringLiteral("spanTriggers"));
        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("spanTriggers")),
                                          Q_ARG(int, 0), Q_ARG(int, 0), Q_ARG(int, -1)));
        QCOMPARE(general->values()->value(QStringLiteral("spanTriggers")), origSpanTriggers);
        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("spanTriggers")),
                                          Q_ARG(int, 0), Q_ARG(int, 0), Q_ARG(int, static_cast<int>(Qt::LeftButton))));
        QCOMPARE(general->values()->value(QStringLiteral("spanTriggers")), origSpanTriggers);
        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("spanTriggers")),
                                          Q_ARG(int, 0), Q_ARG(int, 0), Q_ARG(int, 0x40000000)));
        QCOMPARE(general->values()->value(QStringLiteral("spanTriggers")), origSpanTriggers);

        // Valid trigger update succeeds and removeTrigger rejects non-trigger anchor.
        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("spanTriggers")),
                                          Q_ARG(int, 0), Q_ARG(int, static_cast<int>(Qt::ControlModifier)),
                                          Q_ARG(int, static_cast<int>(Qt::RightButton))));
        QVariantList labels;
        QVERIFY(QMetaObject::invokeMethod(general, "triggerLabels", Q_RETURN_ARG(QVariantList, labels),
                                          Q_ARG(QString, QStringLiteral("spanTriggers"))));
        QVERIFY(!labels.isEmpty());
        QCOMPARE(labels.constFirst().toStringList(), QStringList({QStringLiteral("Ctrl"), QStringLiteral("Right")}));
        QVERIFY(QMetaObject::invokeMethod(general, "removeTrigger", Q_ARG(QString, QStringLiteral("adjacentThreshold")),
                                          Q_ARG(int, 0)));
        QCOMPARE(general->values()->value(QStringLiteral("adjacentThreshold")), origThresholdVal);
    }

    void coexistence_loadsWithPlacementModuleWithoutSingletonClash()
    {
        const QString modulesDir = stagedCoexistenceDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("coexist")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));

        PhosphorControl::ApplicationController app;
        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.setPrimaryModule(QStringLiteral("placement"));
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement"), &error), qPrintable(error));
        QVERIFY2(host.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));

        // New placement-snapping pages are registered.
        auto* snappingGeneral = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-snapping:snapping-general")));
        auto* snappingLayouts = app.registry()->controller(QStringLiteral("placement-snapping:snapping-layouts"));
        QVERIFY(snappingGeneral != nullptr);
        QVERIFY(snappingLayouts != nullptr);

        // Superseded legacy snapping pages were omitted by placement.so.
        const QStringList omitted = host.omittedPages(QStringLiteral("placement"));
        QVERIFY(omitted.contains(QStringLiteral("placement:snapping-simple")));
        QVERIFY(omitted.contains(QStringLiteral("placement:snapping-layouts")));
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     app.registry()->controller(QStringLiteral("placement:snapping-simple"))),
                 nullptr);
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     app.registry()->controller(QStringLiteral("placement:snapping-layouts"))),
                 nullptr);

        // Transition and consolidated pages remain reachable.
        QVERIFY(app.registry()->controller(QStringLiteral("placement:snapping-window-behavior")) != nullptr);
        QVERIFY(app.registry()->controller(QStringLiteral("placement:snapping-zoneselector")) != nullptr);
        QVERIFY(app.registry()->controller(QStringLiteral("placement:priority")) != nullptr);
        QVERIFY(app.registry()->controller(QStringLiteral("placement:shortcuts")) != nullptr);

        // Only placement-snapping owns the Snapping toggle (no duplicate on placement:snapping).
        QVERIFY(app.pageToggle(QStringLiteral("placement-snapping:snapping")) != nullptr);
        QCOMPARE(app.pageToggle(QStringLiteral("placement:snapping")), nullptr);

        // Standalone Snapping group (Order 50) sorts ahead of legacy transition
        // group (Order 51) inside @category/window-management even when
        // placement.so loaded first.
        {
            const auto children = app.registry()->childPages(QStringLiteral("@category/window-management"));
            int standaloneIdx = -1;
            int legacyIdx = -1;
            for (int i = 0; i < children.size(); ++i) {
                if (children.at(i).id == QLatin1String("placement-snapping:snapping")) {
                    standaloneIdx = i;
                } else if (children.at(i).id == QLatin1String("placement:snapping")) {
                    legacyIdx = i;
                }
            }
            QVERIFY(standaloneIdx >= 0);
            QVERIFY(legacyIdx >= 0);
            QVERIFY2(
                standaloneIdx < legacyIdx,
                qPrintable(QStringLiteral("Expected placement-snapping:snapping (%1) before placement:snapping (%2)")
                               .arg(standaloneIdx)
                               .arg(legacyIdx)));
        }

        // Shared Settings instance: editing adjacentThreshold in placement-snapping
        // immediately reflects in placement:snapping-overlay-behavior and applies cleanly.
        auto* overlayBehavior = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement:snapping-overlay-behavior")));
        QVERIFY(overlayBehavior != nullptr);

        snappingGeneral->values()->setProperty("adjacentThreshold", 95);
        QTRY_COMPARE(overlayBehavior->values()->value(QStringLiteral("edgeThreshold")).toInt(), 95);

        app.applyAll();
        QTRY_VERIFY(!app.isDirty());
        QCOMPARE(snappingGeneral->values()->value(QStringLiteral("adjacentThreshold")).toInt(), 95);
        QCOMPARE(overlayBehavior->values()->value(QStringLiteral("edgeThreshold")).toInt(), 95);

        // Cross-module Discard / Reset / toggle-off consistency:
        // Editing a remaining snapping page owned by placement.so makes
        // placement-snapping's Snapping toggle warn before disabling and discard
        // that pending edit when toggled off.
        auto* windowBehavior = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement:snapping-window-behavior")));
        QVERIFY(windowBehavior != nullptr);
        PhosphorControl::PageToggle* toggle = app.pageToggle(QStringLiteral("placement-snapping:snapping"));
        QVERIFY(toggle != nullptr);
        if (!toggle->isChecked()) {
            toggle->requestChecked(true);
            QTRY_VERIFY(toggle->isChecked());
            app.applyAll();
            QTRY_VERIFY(!app.isDirty());
        }

        // Flip a boolean anchor on placement:snapping-window-behavior.
        QString flippedAnchor;
        bool origBool = false;
        for (const QString& anchor : windowBehavior->anchors()) {
            const QVariant val = windowBehavior->values()->value(anchor);
            if (val.typeId() == QMetaType::Bool) {
                flippedAnchor = anchor;
                origBool = val.toBool();
                windowBehavior->values()->setProperty(anchor.toUtf8().constData(), !origBool);
                break;
            }
        }
        QVERIFY(!flippedAnchor.isEmpty());
        QTRY_VERIFY(!toggle->uncheckConfirmation().isEmpty());

        toggle->requestChecked(false);
        QTRY_VERIFY(!toggle->isChecked());
        QCOMPARE(windowBehavior->values()->value(flippedAnchor).toBool(), origBool);
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
    }

    void coexistence_legacySnappingPagesHideDuplicatesAndFallbackShowsThem()
    {
        auto findItem = [](QQuickItem* root, const QString& objectName) -> QQuickItem* {
            QQuickItem* found = nullptr;
            auto walk = [&](auto& self, QQuickItem* node) -> void {
                if (node == nullptr || found != nullptr) {
                    return;
                }
                if (node->objectName() == objectName) {
                    found = node;
                    return;
                }
                for (QQuickItem* child : node->childItems()) {
                    self(self, child);
                }
            };
            walk(walk, root);
            return found;
        };

        auto loadPageInWindow = [](QQmlEngine& engine, const QUrl& pageUrl, QObject* controller,
                                   PhosphorControl::ApplicationController* app, QQuickWindow& window) -> QQuickItem* {
            QQmlComponent wrapper(&engine);
            wrapper.setData(QByteArrayLiteral(R"(
                import QtQuick
                import Phosphor.Design
                Item {
                    id: host
                    required property url pageSource
                    required property QtObject pageController
                    required property QtObject settingsApp
                    property alias loadedItem: loader.item
                    width: 1000
                    height: 820
                    Component.onCompleted: {
                        Motion.reduced = true;
                        Theme.followDesktop = false;
                        Theme.scheme = "dark";
                    }
                    Loader {
                        id: loader
                        anchors.fill: parent
                        Component.onCompleted: {
                            setSource(host.pageSource, {
                                "controller": host.pageController,
                                "settingsApp": host.settingsApp
                            });
                        }
                    }
                }
            )"),
                            QUrl(QStringLiteral("qrc:/test/SnappingDedupHost.qml")));
            if (!wrapper.isReady()) {
                qWarning().noquote() << wrapper.errorString();
                return nullptr;
            }
            QVariantMap initProps{
                {QStringLiteral("pageSource"), pageUrl},
                {QStringLiteral("pageController"), QVariant::fromValue(controller)},
                {QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(app)},
            };
            std::unique_ptr<QObject> obj(wrapper.createWithInitialProperties(initProps));
            auto* item = qobject_cast<QQuickItem*>(obj.get());
            if (item == nullptr) {
                return nullptr;
            }
            item->setParent(&window);
            obj.release();
            window.resize(1000, 820);
            item->setParentItem(window.contentItem());
            window.show();
            if (!QTest::qWaitForWindowExposed(&window)) {
                return nullptr;
            }
            QTest::qWait(80);
            return item->property("loadedItem").value<QQuickItem*>();
        };

        // 1. Coexistence: placement.so + placement-snapping.so (no tiling/scrolling).
        {
            const QString modulesDir = stagedCoexistenceDir();
            QVERIFY(!modulesDir.isEmpty());
            QTemporaryDir root(stagingTemplate(QStringLiteral("snapping-dedup-on")));
            QVERIFY(root.isValid());

            PhosphorControl::ApplicationController app;
            PhosphorControl::SearchController search(&app);
            search.setLimit(-1);
            PhosphorControl::ModuleHost host(&app);
            host.setSearchController(&search);
            host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
            host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
            host.setConfigRedirect(root.filePath(QStringLiteral("config")));
            host.setLiveReload(false);
            host.setLocale(QLocale::c());
            host.setPrimaryModule(QStringLiteral("placement"));
            host.start();

            QString error;
            QVERIFY2(host.loadModule(QStringLiteral("placement"), &error), qPrintable(error));
            QVERIFY2(host.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));

            auto* overlayCtrl = app.registry()->controller(QStringLiteral("placement:snapping-overlay-behavior"));
            auto* windowCtrl = app.registry()->controller(QStringLiteral("placement:snapping-window-behavior"));
            auto* scrollingCtrl = app.registry()->controller(QStringLiteral("placement:scrolling-window"));
            auto* snappingGeneral = qobject_cast<PhosphorControl::ConfigPageController*>(
                app.registry()->controller(QStringLiteral("placement-snapping:snapping-general")));
            QVERIFY(overlayCtrl != nullptr);
            QVERIFY(windowCtrl != nullptr);
            QVERIFY(scrollingCtrl != nullptr);
            QVERIFY(snappingGeneral != nullptr);

            // Module presence flags are independent per mode.
            QCOMPARE(overlayCtrl->property("hasStandaloneSnappingModule").toBool(), true);
            QCOMPARE(overlayCtrl->property("hasStandaloneTilingModule").toBool(), false);
            QCOMPARE(overlayCtrl->property("hasStandaloneScrollingModule").toBool(), false);
            QCOMPARE(windowCtrl->property("hasStandaloneSnappingModule").toBool(), true);
            QCOMPARE(scrollingCtrl->property("hasStandaloneSnappingModule").toBool(), true);
            QCOMPARE(scrollingCtrl->property("hasStandaloneScrollingModule").toBool(), false);

            // Search providers omit snapping fallback entries when placement-snapping is present,
            // while keeping scrolling fallback entries (since placement-scrolling is absent).
            int scrollingFallbackCount = 0;
            for (const PhosphorControl::ISearchProvider* provider : host.searchProviders(QStringLiteral("placement"))) {
                for (const PhosphorControl::SearchEntry& entry : provider->searchEntries()) {
                    QVERIFY2(entry.pageId != QLatin1String("placement:snapping-overlay-behavior")
                                 && entry.pageId != QLatin1String("placement:snapping-window-behavior"),
                             qPrintable(QStringLiteral("Unexpected duplicate snapping search entry: ") + entry.title));
                    if (entry.pageId == QLatin1String("placement:scrolling-window")) {
                        ++scrollingFallbackCount;
                    }
                }
            }
            QCOMPARE(scrollingFallbackCount, 20);

            // Combined static + dynamic SearchController index yields zero duplicate
            // hits for snapping fallback entries while keeping unique legacy rows and
            // standalone placement-snapping entries searchable.
            auto searchHitsFor = [&](const QString& query, const QString& pageId, const QString& anchor) {
                search.setQuery(query);
                int hits = 0;
                for (const QVariant& v : search.results()) {
                    const QVariantMap m = v.toMap();
                    if (m.value(QStringLiteral("pageId")).toString() == pageId
                        && m.value(QStringLiteral("anchor")).toString() == anchor) {
                        ++hits;
                    }
                }
                return hits;
            };
            QCOMPARE(searchHitsFor(QStringLiteral("Span modifier"),
                                   QStringLiteral("placement:snapping-overlay-behavior"),
                                   QStringLiteral("spanModifier")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Edge threshold"),
                                   QStringLiteral("placement:snapping-overlay-behavior"),
                                   QStringLiteral("edgeThreshold")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Show zones on all monitors"),
                                   QStringLiteral("placement:snapping-overlay-behavior"),
                                   QStringLiteral("showZonesOnAllMonitors")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Always show after snapping"),
                                   QStringLiteral("placement:snapping-window-behavior"),
                                   QStringLiteral("alwaysShowAfterSnapping")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Hold to enable"),
                                   QStringLiteral("placement:snapping-window-behavior"),
                                   QStringLiteral("holdToEnable")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Release grace period"),
                                   QStringLiteral("placement:snapping-overlay-behavior"),
                                   QStringLiteral("zoneSpanReleaseGracePeriod")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Release grace period"),
                                   QStringLiteral("placement:snapping-window-behavior"),
                                   QStringLiteral("snapAssistReleaseGracePeriod")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Window picker"),
                                   QStringLiteral("placement-snapping:snapping-general"),
                                   QStringLiteral("snapAssistEnabled")),
                     1);

            // SnappingOverlayBehaviorPage: hides Zone span duplicates + Display section;
            // keeps Triggers + zoneSpanReleaseGracePeriod visible with no top divider.
            QQmlEngine engine;
            QQuickWindow overlayWin;
            QQuickItem* overlayPage = loadPageInWindow(
                engine, app.registry()->entry(QStringLiteral("placement:snapping-overlay-behavior")).qmlSource,
                overlayCtrl, &app, overlayWin);
            QVERIFY(overlayPage != nullptr);

            for (const QString& hidden : {QStringLiteral("zoneSpanSwitch"), QStringLiteral("row_spanModifier"),
                                          QStringLiteral("row_zoneSpanToggleMode"), QStringLiteral("row_edgeThreshold"),
                                          QStringLiteral("sectionDisplay")}) {
                QQuickItem* item = findItem(overlayPage, hidden);
                QVERIFY2(item != nullptr, qPrintable(hidden));
                QVERIFY2(!item->isVisible(), qPrintable(QStringLiteral("Expected hidden: ") + hidden));
            }
            for (const QString& shown : {QStringLiteral("sectionTriggers"), QStringLiteral("row_activateOnEveryDrag"),
                                         QStringLiteral("row_holdToActivate"), QStringLiteral("row_triggersToggleMode"),
                                         QStringLiteral("row_releaseGracePeriod"), QStringLiteral("sectionZoneSpan"),
                                         QStringLiteral("row_zoneSpanReleaseGracePeriod")}) {
                QQuickItem* item = findItem(overlayPage, shown);
                QVERIFY2(item != nullptr, qPrintable(shown));
                QVERIFY2(item->isVisible(), qPrintable(QStringLiteral("Expected visible: ") + shown));
                QVERIFY2(item->height() > 0.0, qPrintable(QStringLiteral("Expected non-empty height: ") + shown));
            }
            QQuickItem* zoneSpanSwitch = findItem(overlayPage, QStringLiteral("zoneSpanSwitch"));
            QVERIFY(zoneSpanSwitch != nullptr);
            QVERIFY(zoneSpanSwitch->parentItem() != nullptr);
            QCOMPARE(zoneSpanSwitch->parentItem()->width(), 0.0);

            QQuickItem* spanGraceRow = findItem(overlayPage, QStringLiteral("row_zoneSpanReleaseGracePeriod"));
            QVERIFY(spanGraceRow != nullptr);
            QCOMPARE(spanGraceRow->y(), 0.0);

            // Toggling zoneSpan and zoneSpanToggleMode through SnappingGeneralController
            // live-updates enabled state on row_zoneSpanReleaseGracePeriod.
            snappingGeneral->values()->setProperty("zoneSpan", true);
            snappingGeneral->values()->setProperty("zoneSpanToggleMode", false);
            QTRY_VERIFY(spanGraceRow->isEnabled());
            snappingGeneral->values()->setProperty("zoneSpanToggleMode", true);
            QTRY_VERIFY(!spanGraceRow->isEnabled());
            snappingGeneral->values()->setProperty("zoneSpanToggleMode", false);
            QTRY_VERIFY(spanGraceRow->isEnabled());
            snappingGeneral->values()->setProperty("zoneSpan", false);
            QTRY_VERIFY(!spanGraceRow->isEnabled());
            overlayWin.hide();

            // SnappingWindowBehaviorPage: hides Snap Assist duplicates; keeps
            // snapAssistReleaseGracePeriod (at y==0), Window handling, and Focus visible.
            QQuickWindow windowWin;
            QQuickItem* windowPage = loadPageInWindow(
                engine, app.registry()->entry(QStringLiteral("placement:snapping-window-behavior")).qmlSource,
                windowCtrl, &app, windowWin);
            QVERIFY(windowPage != nullptr);

            for (const QString& hidden :
                 {QStringLiteral("snapAssistSwitch"), QStringLiteral("row_alwaysShowAfterSnapping"),
                  QStringLiteral("row_holdToEnable")}) {
                QQuickItem* item = findItem(windowPage, hidden);
                QVERIFY2(item != nullptr, qPrintable(hidden));
                QVERIFY2(!item->isVisible(), qPrintable(QStringLiteral("Expected hidden: ") + hidden));
            }
            for (const QString& shown :
                 {QStringLiteral("sectionSnapAssist"), QStringLiteral("row_snapAssistReleaseGracePeriod"),
                  QStringLiteral("sectionWindowHandling"), QStringLiteral("sectionFocus")}) {
                QQuickItem* item = findItem(windowPage, shown);
                QVERIFY2(item != nullptr, qPrintable(shown));
                QVERIFY2(item->isVisible(), qPrintable(QStringLiteral("Expected visible: ") + shown));
                QVERIFY2(item->height() > 0.0, qPrintable(QStringLiteral("Expected non-empty height: ") + shown));
            }
            QQuickItem* snapAssistSwitch = findItem(windowPage, QStringLiteral("snapAssistSwitch"));
            QVERIFY(snapAssistSwitch != nullptr);
            QVERIFY(snapAssistSwitch->parentItem() != nullptr);
            QCOMPARE(snapAssistSwitch->parentItem()->width(), 0.0);

            QQuickItem* snapAssistGraceRow = findItem(windowPage, QStringLiteral("row_snapAssistReleaseGracePeriod"));
            QVERIFY(snapAssistGraceRow != nullptr);
            QCOMPARE(snapAssistGraceRow->y(), 0.0);

            // Toggling snapAssist and snapAssistEnabled through SnappingGeneralController
            // live-updates enabled state on row_snapAssistReleaseGracePeriod.
            snappingGeneral->values()->setProperty("snapAssist", true);
            snappingGeneral->values()->setProperty("snapAssistEnabled", false);
            QTRY_VERIFY(snapAssistGraceRow->isEnabled());
            snappingGeneral->values()->setProperty("snapAssistEnabled", true);
            QTRY_VERIFY(!snapAssistGraceRow->isEnabled());
            snappingGeneral->values()->setProperty("snapAssistEnabled", false);
            QTRY_VERIFY(snapAssistGraceRow->isEnabled());
            snappingGeneral->values()->setProperty("snapAssist", false);
            QTRY_VERIFY(!snapAssistGraceRow->isEnabled());
            app.discardAll();
            windowWin.hide();
        }

        // 2. Fallback: placement.so alone (no placement-snapping.so).
        {
            QTemporaryDir stagingDir(stagingTemplate(QStringLiteral("snapping-dedup-off-mod")));
            QVERIFY(stagingDir.isValid());
            const QString controlDir = stagingDir.filePath(QStringLiteral("control"));
            QVERIFY(QDir().mkpath(controlDir));
            QVERIFY(stagePlugin(QStringLiteral(P_MODULE_PLUGIN), controlDir + QStringLiteral("/placement.so")));

            QTemporaryDir root(stagingTemplate(QStringLiteral("snapping-dedup-off")));
            QVERIFY(root.isValid());

            PhosphorControl::ApplicationController app;
            PhosphorControl::SearchController search(&app);
            search.setLimit(-1);
            PhosphorControl::ModuleHost host(&app);
            host.setSearchController(&search);
            host.setSearchPaths({{controlDir, PhosphorRegistry::PluginOrigin::Development}});
            host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
            host.setConfigRedirect(root.filePath(QStringLiteral("config")));
            host.setLiveReload(false);
            host.setLocale(QLocale::c());
            host.setPrimaryModule(QStringLiteral("placement"));
            host.start();

            QString error;
            QVERIFY2(host.loadModule(QStringLiteral("placement"), &error), qPrintable(error));

            auto* overlayCtrl = app.registry()->controller(QStringLiteral("placement:snapping-overlay-behavior"));
            auto* windowCtrl = app.registry()->controller(QStringLiteral("placement:snapping-window-behavior"));
            QVERIFY(overlayCtrl != nullptr);
            QVERIFY(windowCtrl != nullptr);
            QCOMPARE(overlayCtrl->property("hasStandaloneSnappingModule").toBool(), false);
            QCOMPARE(windowCtrl->property("hasStandaloneSnappingModule").toBool(), false);

            auto searchHitsFor = [&](const QString& query, const QString& pageId, const QString& anchor) {
                search.setQuery(query);
                int hits = 0;
                for (const QVariant& v : search.results()) {
                    const QVariantMap m = v.toMap();
                    if (m.value(QStringLiteral("pageId")).toString() == pageId
                        && m.value(QStringLiteral("anchor")).toString() == anchor) {
                        ++hits;
                    }
                }
                return hits;
            };
            QCOMPARE(searchHitsFor(QStringLiteral("Span modifier"),
                                   QStringLiteral("placement:snapping-overlay-behavior"),
                                   QStringLiteral("spanModifier")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Edge threshold"),
                                   QStringLiteral("placement:snapping-overlay-behavior"),
                                   QStringLiteral("edgeThreshold")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Show zones on all monitors"),
                                   QStringLiteral("placement:snapping-overlay-behavior"),
                                   QStringLiteral("showZonesOnAllMonitors")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Always show after snapping"),
                                   QStringLiteral("placement:snapping-window-behavior"),
                                   QStringLiteral("alwaysShowAfterSnapping")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Hold to enable"),
                                   QStringLiteral("placement:snapping-window-behavior"),
                                   QStringLiteral("holdToEnable")),
                     1);

            QQmlEngine engine;
            QQuickWindow overlayWin;
            QQuickItem* overlayPage = loadPageInWindow(
                engine, app.registry()->entry(QStringLiteral("placement:snapping-overlay-behavior")).qmlSource,
                overlayCtrl, &app, overlayWin);
            QVERIFY(overlayPage != nullptr);
            for (const QString& shown :
                 {QStringLiteral("zoneSpanSwitch"), QStringLiteral("row_spanModifier"),
                  QStringLiteral("row_zoneSpanToggleMode"), QStringLiteral("row_zoneSpanReleaseGracePeriod"),
                  QStringLiteral("row_edgeThreshold"), QStringLiteral("sectionDisplay"),
                  QStringLiteral("row_showZonesOnAllMonitors"), QStringLiteral("row_filterByAspectRatio")}) {
                QQuickItem* item = findItem(overlayPage, shown);
                QVERIFY2(item != nullptr, qPrintable(shown));
                QVERIFY2(item->isVisible(), qPrintable(QStringLiteral("Expected fallback visible: ") + shown));
            }
            overlayWin.hide();

            QQuickWindow windowWin;
            QQuickItem* windowPage = loadPageInWindow(
                engine, app.registry()->entry(QStringLiteral("placement:snapping-window-behavior")).qmlSource,
                windowCtrl, &app, windowWin);
            QVERIFY(windowPage != nullptr);
            for (const QString& shown :
                 {QStringLiteral("snapAssistSwitch"), QStringLiteral("row_alwaysShowAfterSnapping"),
                  QStringLiteral("row_holdToEnable"), QStringLiteral("row_snapAssistReleaseGracePeriod")}) {
                QQuickItem* item = findItem(windowPage, shown);
                QVERIFY2(item != nullptr, qPrintable(shown));
                QVERIFY2(item->isVisible(), qPrintable(QStringLiteral("Expected fallback visible: ") + shown));
            }
            windowWin.hide();
        }
    }

    void coexistence_snappingLoadedBeforePlacementAndSimultaneousControllers()
    {
        const QString modulesDir = stagedCoexistenceDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("reverse-dual")));
        QVERIFY(root.isValid());
        const QString redirectA = root.filePath(QStringLiteral("config-a"));
        const QString redirectB = root.filePath(QStringLiteral("config-b"));

        // Controller A loads placement-snapping BEFORE placement.
        PhosphorControl::ApplicationController appA;
        PhosphorControl::ModuleHost hostA(&appA);
        hostA.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        hostA.setSentinelPath(root.filePath(QStringLiteral("control-loading-a")));
        hostA.setConfigRedirect(redirectA);
        hostA.setLiveReload(false);
        hostA.setLocale(QLocale::c());
        hostA.setPrimaryModule(QStringLiteral("placement"));
        hostA.start();

        QString error;
        QVERIFY2(hostA.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));
        QVERIFY2(hostA.loadModule(QStringLiteral("placement"), &error), qPrintable(error));

        auto* generalA = qobject_cast<PhosphorControl::ConfigPageController*>(
            appA.registry()->controller(QStringLiteral("placement-snapping:snapping-general")));
        auto* overlayA = qobject_cast<PhosphorControl::ConfigPageController*>(
            appA.registry()->controller(QStringLiteral("placement:snapping-overlay-behavior")));
        QVERIFY(generalA != nullptr);
        QVERIFY(overlayA != nullptr);

        // Shared Settings works identically when placement-snapping loaded first.
        generalA->values()->setProperty("adjacentThreshold", 65);
        QTRY_COMPARE(overlayA->values()->value(QStringLiteral("edgeThreshold")).toInt(), 65);
        appA.applyAll();
        QTRY_VERIFY(!appA.isDirty());

        // Simultaneous second ApplicationController stays isolated from appA.
        PhosphorControl::ApplicationController appB;
        PhosphorControl::ModuleHost hostB(&appB);
        hostB.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        hostB.setSentinelPath(root.filePath(QStringLiteral("control-loading-b")));
        hostB.setConfigRedirect(redirectB);
        hostB.setLiveReload(false);
        hostB.setLocale(QLocale::c());
        hostB.setPrimaryModule(QStringLiteral("placement"));
        hostB.start();

        QVERIFY2(hostB.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));
        QVERIFY2(hostB.loadModule(QStringLiteral("placement"), &error), qPrintable(error));

        auto* generalB = qobject_cast<PhosphorControl::ConfigPageController*>(
            appB.registry()->controller(QStringLiteral("placement-snapping:snapping-general")));
        QVERIFY(generalB != nullptr);
        QVERIFY(generalB != generalA);

        generalB->values()->setProperty("adjacentThreshold", 110);
        QTRY_VERIFY(appB.isDirty());
        QVERIFY(!appA.isDirty());
        QCOMPARE(generalA->values()->value(QStringLiteral("adjacentThreshold")).toInt(), 65);
        QCOMPARE(generalB->values()->value(QStringLiteral("adjacentThreshold")).toInt(), 110);

        appB.discardAll();
        QTRY_VERIFY(!appB.isDirty());
    }

    void offscreenSoftwareRender_generalAndLayoutsLightAndDark()
    {
        const QString modulesDir = stagedSnappingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("render")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));

        // Isolate XDG_DATA_HOME so each render run starts with a clean user
        // layout directory and produces deterministic screenshots.
        const QByteArray savedDataHome = qgetenv("XDG_DATA_HOME");
        const bool hadDataHome = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", root.filePath(QStringLiteral("data")).toUtf8());
        const auto restoreDataHome = qScopeGuard([savedDataHome, hadDataHome] {
            if (hadDataHome) {
                qputenv("XDG_DATA_HOME", savedDataHome);
            } else {
                qunsetenv("XDG_DATA_HOME");
            }
        });

        PhosphorControl::ApplicationController app;
        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));

        auto* general = app.registry()->controller(QStringLiteral("placement-snapping:snapping-general"));
        auto* layouts = app.registry()->controller(QStringLiteral("placement-snapping:snapping-layouts"));
        QVERIFY(general != nullptr);
        QVERIFY(layouts != nullptr);

        // Put one modified value and one user layout in place so screenshots show
        // per-row reset indicators, active sections, and both Included + Mine cards.
        auto* generalConfig = qobject_cast<PhosphorControl::ConfigPageController*>(general);
        QVERIFY(generalConfig != nullptr);
        generalConfig->values()->setProperty("zoneSpan", true);
        generalConfig->values()->setProperty("adjacentThreshold", 40);
        generalConfig->values()->setProperty("snapAssist", true);
        generalConfig->values()->setProperty("snapAssistEnabled", false);

        QString customId;
        QVERIFY(QMetaObject::invokeMethod(layouts, "createLayout", Q_RETURN_ARG(QString, customId),
                                          Q_ARG(QString, QStringLiteral("Code and docs")),
                                          Q_ARG(QString, QStringLiteral("priority"))));
        QVERIFY(!customId.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(layouts, "setDefaultLayout", Q_ARG(QString, customId)));

        QQmlEngine engine;
        const QString shotDir = qEnvironmentVariable("PHASE5A_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        const auto renderPage = [&](const QUrl& pageUrl, QObject* pageController, bool dark, const QString& fileName) {
            // Host window wrapper sets Phosphor.Design.Theme.dark and fills the
            // window with Theme.canvas so light and dark renders have authentic surfaces.
            QQmlComponent wrapper(&engine);
            wrapper.setData(QByteArrayLiteral(R"(
                import QtQuick
                import Phosphor.Design
                Item {
                    id: host
                    property bool darkMode: true
                    property url pageSource
                    property var pageController
                    property var settingsApp

                    width: 1000
                    height: 820

                    Component.onCompleted: {
                        Theme.followDesktop = false;
                        Theme.scheme = darkMode ? "dark" : "light";
                    }
                    onDarkModeChanged: {
                        Theme.followDesktop = false;
                        Theme.scheme = darkMode ? "dark" : "light";
                    }

                    Rectangle {
                        anchors.fill: parent
                        color: Theme.surface
                    }

                    Loader {
                        id: loader
                        x: Metrics.space16
                        y: Metrics.space16
                        width: host.width - 2 * Metrics.space16
                        height: host.height - 2 * Metrics.space16
                        Component.onCompleted: {
                            setSource(host.pageSource, {
                                "controller": host.pageController,
                                "settingsApp": host.settingsApp
                            });
                        }
                    }
                }
            )"),
                            QUrl(QStringLiteral("qrc:/test/HostWrapper.qml")));
            QVERIFY2(wrapper.isReady(), qPrintable(wrapper.errorString()));

            QVariantMap initProps;
            initProps.insert(QStringLiteral("darkMode"), dark);
            initProps.insert(QStringLiteral("pageSource"), pageUrl);
            initProps.insert(QStringLiteral("pageController"), QVariant::fromValue(pageController));
            initProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&app));

            std::unique_ptr<QObject> obj(wrapper.createWithInitialProperties(initProps));
            QVERIFY2(obj != nullptr, qPrintable(wrapper.errorString()));
            auto* item = qobject_cast<QQuickItem*>(obj.get());
            QVERIFY(item != nullptr);

            QQuickWindow window;
            window.resize(1000, 820);
            item->setParentItem(window.contentItem());
            window.show();
            QTest::qWait(120);

            const QImage img = window.grabWindow();
            QVERIFY2(!img.isNull(), qPrintable(fileName));
            QCOMPARE(img.width(), 1000);
            QCOMPARE(img.height(), 820);
            QVERIFY2(imageHasVisualVariance(img), qPrintable(QStringLiteral("Rendered blank image: ") + fileName));

            if (fileName.startsWith(QLatin1String("snapping-layouts-"))) {
                QQuickItem* firstPreview = nullptr;
                auto findPreview = [&firstPreview](auto& self, QQuickItem* node) -> void {
                    if (node == nullptr || firstPreview != nullptr) {
                        return;
                    }
                    if (node->objectName() == QLatin1String("layoutCardPreview")) {
                        firstPreview = node;
                        return;
                    }
                    for (QQuickItem* child : node->childItems()) {
                        self(self, child);
                    }
                };
                findPreview(findPreview, item);
                QVERIFY(firstPreview != nullptr);
                QVERIFY(firstPreview->width() > 200.0);
                qreal minLeft = firstPreview->width();
                qreal maxRight = 0.0;
                for (const QQuickItem* child : firstPreview->childItems()) {
                    if (child->width() > 0.0 && child->height() > 0.0) {
                        minLeft = qMin(minLeft, child->x());
                        maxRight = qMax(maxRight, child->x() + child->width());
                    }
                }
                const qreal rightMargin = firstPreview->width() - maxRight;
                QVERIFY2(qAbs(minLeft - rightMargin) <= 2.0,
                         qPrintable(QStringLiteral("Zones not horizontally centered in LayoutPreview: left=%1 right=%2")
                                        .arg(minLeft)
                                        .arg(rightMargin)));
            }

            if (!shotDir.isEmpty()) {
                const QString outPath = shotDir + QLatin1Char('/') + fileName;
                QVERIFY2(img.save(outPath), qPrintable(outPath));
            }
            window.hide();
        };

        const QUrl generalUrl = app.registry()->entry(QStringLiteral("placement-snapping:snapping-general")).qmlSource;
        const QUrl layoutsUrl = app.registry()->entry(QStringLiteral("placement-snapping:snapping-layouts")).qmlSource;
        QVERIFY(generalUrl.isValid());
        QVERIFY(layoutsUrl.isValid());

        renderPage(generalUrl, general, true, QStringLiteral("snapping-general-dark.png"));
        renderPage(generalUrl, general, false, QStringLiteral("snapping-general-light.png"));
        renderPage(layoutsUrl, layouts, true, QStringLiteral("snapping-layouts-dark.png"));
        renderPage(layoutsUrl, layouts, false, QStringLiteral("snapping-layouts-light.png"));
    }

    /// The count of a card goes to the catalog, so a language with more than
    /// one plural form gets the form of the number. English has its own text
    /// for one.
    void layoutCards_zoneCountUsesThePluralForms()
    {
        const QString modulesDir = stagedSnappingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());
        QTemporaryDir root(stagingTemplate(QStringLiteral("snapping-plurals")));
        QVERIFY(root.isValid());

        PhosphorControl::ApplicationController app;
        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(root.filePath(QStringLiteral("config")));
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));
        const QString pageId = QStringLiteral("placement-snapping:snapping-layouts");
        QObject* controller = app.registry()->controller(pageId);
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        QQmlComponent component(&engine, app.registry()->entry(pageId).qmlSource);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> page(component.createWithInitialProperties(
            {{QStringLiteral("controller"), QVariant::fromValue(controller)},
             {QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&app)}}));
        QVERIFY2(page != nullptr, qPrintable(component.errorString()));

        const auto label = [&page](int count) {
            QString text;
            const bool called = QMetaObject::invokeMethod(page.get(), "_zoneCountLabel", Q_RETURN_ARG(QString, text),
                                                          Q_ARG(int, count));
            return called ? text : QStringLiteral("not called");
        };
        QCOMPARE(label(0), QStringLiteral("0 zones"));
        QCOMPARE(label(1), QStringLiteral("1 zone"));
        QCOMPARE(label(2), QStringLiteral("2 zones"));

        PluralFormsTranslator translator("SnappingLayoutsPage");
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const auto removeTranslator = qScopeGuard([&translator] {
            QCoreApplication::removeTranslator(&translator);
        });
        QCOMPARE(label(2), QStringLiteral("few: 2 zones"));
        QCOMPARE(label(5), QStringLiteral("many: 5 zones"));
    }

    void newLayoutDialog_returnKeyCreatesExactlyOneLayout()
    {
        const QString modulesDir = stagedSnappingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("dialog-return")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));

        const QByteArray savedDataHome = qgetenv("XDG_DATA_HOME");
        const bool hadDataHome = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", root.filePath(QStringLiteral("data")).toUtf8());
        const auto restoreDataHome = qScopeGuard([savedDataHome, hadDataHome] {
            if (hadDataHome) {
                qputenv("XDG_DATA_HOME", savedDataHome);
            } else {
                qunsetenv("XDG_DATA_HOME");
            }
        });

        PhosphorControl::ApplicationController app;
        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));

        auto* layouts = app.registry()->controller(QStringLiteral("placement-snapping:snapping-layouts"));
        QVERIFY(layouts != nullptr);
        const QUrl layoutsUrl = app.registry()->entry(QStringLiteral("placement-snapping:snapping-layouts")).qmlSource;
        QVERIFY(layoutsUrl.isValid());

        QQmlEngine engine;
        QQmlComponent component(&engine, layoutsUrl);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("controller"), QVariant::fromValue(layouts));
        initProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&app));
        std::unique_ptr<QObject> obj(component.createWithInitialProperties(initProps));
        QVERIFY2(obj != nullptr, qPrintable(component.errorString()));
        auto* pageItem = qobject_cast<QQuickItem*>(obj.get());
        QVERIFY(pageItem != nullptr);

        QQuickWindow window;
        window.resize(1000, 820);
        pageItem->setParentItem(window.contentItem());
        pageItem->setSize(QSizeF(1000, 820));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.requestActivate();
        QTest::qWait(50);

        auto* popup = pageItem->findChild<QObject*>(QStringLiteral("newLayoutPopup"));
        auto* card = pageItem->findChild<QObject*>(QStringLiteral("newLayoutCard"));
        auto* nameField = pageItem->findChild<QQuickItem*>(QStringLiteral("newLayoutNameField"));
        QVERIFY(popup != nullptr);
        QVERIFY(card != nullptr);
        QVERIFY(nameField != nullptr);

        const int beforeCount = layouts->property("layouts").toList().size();

        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        nameField->forceActiveFocus();
        QTRY_VERIFY(nameField->hasActiveFocus());

        QSignalSpy acceptedSpy(card, SIGNAL(accepted()));
        QVERIFY(nameField->setProperty("text", QStringLiteral("Return Key Layout")));
        QCOMPARE(nameField->property("text").toString(), QStringLiteral("Return Key Layout"));

        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_VERIFY(!popup->property("opened").toBool());
        QTest::qWait(50);

        const int afterCount = layouts->property("layouts").toList().size();
        QCOMPARE(afterCount, beforeCount + 1);
        QCOMPARE(acceptedSpy.count(), 1);
        window.hide();
    }

    void triggerEditor_applicationWindowOverlayWithoutBindingLoop()
    {
        const QString modulesDir = stagedSnappingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("trigger-overlay")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));

        PhosphorControl::ApplicationController app;
        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));

        auto* general = app.registry()->controller(QStringLiteral("placement-snapping:snapping-general"));
        QVERIFY(general != nullptr);
        const QUrl generalUrl = app.registry()->entry(QStringLiteral("placement-snapping:snapping-general")).qmlSource;
        QVERIFY(generalUrl.isValid());

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Binding loop")));

        QQmlEngine engine;
        QQmlComponent wrapper(&engine);
        wrapper.setData(QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Controls as QQC2
            QQC2.ApplicationWindow {
                id: win
                readonly property Item overlayItem: QQC2.Overlay.overlay
                property url pageSource
                property var pageController
                property var settingsApp
                width: 1000
                height: 820
                visible: true
                Loader {
                    id: loader
                    objectName: "pageLoader"
                    anchors.fill: parent
                    Component.onCompleted: {
                        setSource(win.pageSource, {
                            "controller": win.pageController,
                            "settingsApp": win.settingsApp
                        });
                    }
                }
            }
        )"),
                        QUrl(QStringLiteral("qrc:/test/SnappingGeneralWindow.qml")));
        QVERIFY2(wrapper.isReady(), qPrintable(wrapper.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageSource"), generalUrl);
        initProps.insert(QStringLiteral("pageController"), QVariant::fromValue(general));
        initProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&app));

        std::unique_ptr<QObject> winObj(wrapper.createWithInitialProperties(initProps));
        QVERIFY2(winObj != nullptr, qPrintable(wrapper.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::qWait(50);

        auto* overlay = window->property("overlayItem").value<QQuickItem*>();
        QVERIFY(overlay != nullptr);

        auto* loader = window->findChild<QObject*>(QStringLiteral("pageLoader"));
        QVERIFY(loader != nullptr);
        auto* pageItem = loader->property("item").value<QQuickItem*>();
        QVERIFY(pageItem != nullptr);

        const QList<QObject*> popups = pageItem->findChildren<QObject*>(QStringLiteral("triggerCapturePopup"));
        QVERIFY2(popups.size() >= 2, "Expected capture popups for spanTriggers and snapAssistTriggers");
        for (QObject* popup : popups) {
            QCOMPARE(popup->property("parent").value<QQuickItem*>(), overlay);
        }

        // Open and close one capture popup to verify no binding loop triggers on open/close.
        QVERIFY(QMetaObject::invokeMethod(popups.constFirst(), "open"));
        QTRY_VERIFY(popups.constFirst()->property("opened").toBool());
        QCOMPARE(popups.constFirst()->property("parent").value<QQuickItem*>(), overlay);
        QVERIFY(QMetaObject::invokeMethod(popups.constFirst(), "close"));
        QTRY_VERIFY(!popups.constFirst()->property("opened").toBool());

        window->hide();

        // Without an ApplicationWindow, Overlay.overlay is null and capturePopup falls back to its TriggerEditor root.
        QQmlComponent standaloneComp(&engine, generalUrl);
        QVERIFY2(standaloneComp.isReady(), qPrintable(standaloneComp.errorString()));
        QVariantMap standaloneProps;
        standaloneProps.insert(QStringLiteral("controller"), QVariant::fromValue(general));
        standaloneProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&app));
        std::unique_ptr<QObject> standaloneObj(standaloneComp.createWithInitialProperties(standaloneProps));
        QVERIFY2(standaloneObj != nullptr, qPrintable(standaloneComp.errorString()));
        const QList<QObject*> standalonePopups =
            standaloneObj->findChildren<QObject*>(QStringLiteral("triggerCapturePopup"));
        QVERIFY2(standalonePopups.size() >= 2, "Expected capture popups in standalone component");
        for (QObject* popup : standalonePopups) {
            auto* editorRoot = qobject_cast<QQuickItem*>(popup->parent());
            QVERIFY(editorRoot != nullptr);
            QCOMPARE(popup->property("parent").value<QQuickItem*>(), editorRoot);
        }
    }
};

QTEST_MAIN(TestPlacementSnappingModule)
#include "test_placement_snapping_module.moc"
