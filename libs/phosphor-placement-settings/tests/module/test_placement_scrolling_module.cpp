// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end tests for the standalone `placement-scrolling` control module:
//   * Zero-Kirigami and zero-PhosphorMotionAnimation QML contract
//   * Standalone load via ModuleHost (4 pages, toggle, search, Apply/Discard/Reset,
//     triggers, presets, tabs, template CRUD, config preservation for other modes)
//   * Mode-mismatch passive notice (missing "scrolling" runtime mode vs present)
//   * New template dialog Return-key single-submit regression guard
//   * Offscreen software rendering of all 4 pages in dark and light themes
//     (optional screenshot export via PHASE5C_SHOT_DIR) with LayoutPreview symmetry check

#include "helpers/PluralFormsTranslator.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/ModuleHost.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/Notice.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/PageToggle.h>
#include <PhosphorControl/SearchController.h>
#include <PhosphorControl/SearchEntry.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>
#include <PhosphorIdentity/ScreenId.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementControlCore/PlacementModeMismatch.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRegistry/PluginCatalog.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorSurface/SurfacePackLocation.h>

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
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
#include <QScreen>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <memory>
#include <mutex>
#include <unistd.h>

#ifndef P_SCROLLING_MODULE_PLUGIN
#error "P_SCROLLING_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_PLUGIN
#error "P_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_STAGING_DIR
#error "P_MODULE_STAGING_DIR must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_SCROLLING_MODULE_QML_DIR
#error "P_SCROLLING_MODULE_QML_DIR must be defined by tests/CMakeLists.txt"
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

QString stagedScrollingOnlyDir()
{
    static QTemporaryDir dir(stagingTemplate(QStringLiteral("scrolling-only")));
    static const QString out = [] {
        if (!dir.isValid()) {
            return QString();
        }
        const QString controlDir = dir.filePath(QStringLiteral("control"));
        if (!QDir().mkpath(controlDir)) {
            return QString();
        }
        if (!stagePlugin(QStringLiteral(P_SCROLLING_MODULE_PLUGIN),
                         controlDir + QStringLiteral("/placement-scrolling.so"))) {
            return QString();
        }
        return controlDir;
    }();
    return out;
}

QString stagedCoexistenceDir()
{
    static QTemporaryDir dir(stagingTemplate(QStringLiteral("scrolling-coexist")));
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
        if (!stagePlugin(QStringLiteral(P_SCROLLING_MODULE_PLUGIN),
                         controlDir + QStringLiteral("/placement-scrolling.so"))) {
            return QString();
        }
        return controlDir;
    }();
    return out;
}

class FakeScrollingPlacementTarget : public QObject
{
    Q_OBJECT

public:
    Q_INVOKABLE QJsonValue status() const
    {
        PhosphorPlacementIpc::PlacementStatus s;
        s.running = true;
        s.locked = false;
        s.apiMajor = PhosphorPlacementIpc::ApiMajor;
        s.apiMinor = PhosphorPlacementIpc::ApiMinor;
        s.hostName = QStringLiteral("test-host");
        s.hostVersion = QStringLiteral("1.0");
        s.capabilities = {QString::fromLatin1(PhosphorPlacementIpc::Capability::Editor)};
        return s.toJson();
    }

Q_SIGNALS:
    void statusChanged(const QJsonObject& payload);
};

class FakeScrollingLayoutsTarget : public QObject
{
    Q_OBJECT

Q_SIGNALS:
    void changed(const QJsonObject& payload);
};

class FakeScrollingModesTarget : public QObject
{
    Q_OBJECT

public:
    Q_INVOKABLE QJsonValue list() const
    {
        return QJsonArray();
    }

Q_SIGNALS:
    void changed(const QJsonObject& payload);
};

class FakeScrollingScreensTarget : public QObject
{
    Q_OBJECT

public:
    QList<PhosphorPlacementIpc::ScreenInfo> screens;

    Q_INVOKABLE QJsonValue list() const
    {
        return PhosphorPlacementIpc::listToJson(screens);
    }

Q_SIGNALS:
    void changed(const QJsonObject& payload);
};

class FakeScrollingAssignmentsTarget : public QObject
{
    Q_OBJECT

public:
    int applyCount = 0;
    QJsonArray lastChanges;
    bool lastSessionOnly = true;

    Q_INVOKABLE QJsonValue states() const
    {
        return QJsonArray();
    }

    Q_INVOKABLE QJsonValue apply(const QJsonArray& changes, bool sessionOnly)
    {
        ++applyCount;
        lastChanges = changes;
        lastSessionOnly = sessionOnly;
        return QJsonObject{{QStringLiteral("ok"), true}};
    }

Q_SIGNALS:
    void changed(const QJsonObject& payload);
};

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

class TestPlacementScrollingModule : public QObject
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

        // Expose bundled data/scrolling-templates through XDG_DATA_DIRS so
        // ScrollingTemplateStore finds the real bundled templates during tests.
        m_xdgDataDir = std::make_unique<QTemporaryDir>(stagingTemplate(QStringLiteral("xdg-data")));
        QVERIFY(m_xdgDataDir->isValid());
        const QString dataLinkRoot = m_xdgDataDir->path();
        const QString suiteDir = dataLinkRoot + QStringLiteral("/phosphor-works");
        QVERIFY(QDir().mkpath(suiteDir));
        const QString templatesTarget = suiteDir + QStringLiteral("/scrolling-templates");
        const QString srcTemplates = QStringLiteral(P_ENGINE_DATA_DIR) + QStringLiteral("/scrolling-templates");
        if (QDir(srcTemplates).exists()) {
            QVERIFY(QDir().mkpath(templatesTarget));
            QDirIterator it(srcTemplates, {QStringLiteral("*.json")}, QDir::Files);
            while (it.hasNext()) {
                const QString file = it.next();
                QVERIFY(QFile::copy(file, templatesTarget + QLatin1Char('/') + QFileInfo(file).fileName()));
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
        const QString qmlDir = QStringLiteral(P_SCROLLING_MODULE_QML_DIR);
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
        QVERIFY2(fileCount >= 6,
                 "Expected ScrollingGeneralPage, ScrollingColumnsPage, ScrollingTemplatesPage, ScrollingTabsPage, "
                 "ScrollingTriggerEditor, and ScrollingPresetListEditor");
    }

    void standalone_loadsPagesSearchAndStaging()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("standalone")));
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

        // Seed config.json with keys for uninstalled modes ("monocle" and "tiling")
        // to prove saving Scrolling never deletes or resets keys of other modes.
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        // Verify metadata and all 4 registered pages.
        const auto meta = host.metadata(QStringLiteral("placement-scrolling"));
        QVERIFY(meta.has_value());
        QCOMPARE(meta->id, QStringLiteral("placement-scrolling"));
        QVERIFY(!meta->version.isEmpty());
        QCOMPARE(meta->version, QStringLiteral(P_PROJECT_VERSION));
        QCOMPARE(meta->icon, QStringLiteral("scrolling"));

        const auto* generalPageMeta = meta->page(QStringLiteral("scrolling-general"));
        const auto* columnsPageMeta = meta->page(QStringLiteral("scrolling-columns"));
        const auto* templatesPageMeta = meta->page(QStringLiteral("scrolling-templates"));
        const auto* tabsPageMeta = meta->page(QStringLiteral("scrolling-tabs"));
        QVERIFY(generalPageMeta != nullptr);
        QVERIFY(columnsPageMeta != nullptr);
        QVERIFY(templatesPageMeta != nullptr);
        QVERIFY(tabsPageMeta != nullptr);
        QCOMPARE(generalPageMeta->icon, QStringLiteral("tune"));
        QCOMPARE(columnsPageMeta->icon, QStringLiteral("bar"));
        QCOMPARE(templatesPageMeta->icon, QStringLiteral("scrolling"));
        QCOMPARE(tabsPageMeta->icon, QStringLiteral("tabs"));

        auto* general = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-general")));
        auto* columns = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-columns")));
        auto* templates = app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-templates"));
        auto* tabs = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-tabs")));
        QVERIFY(general != nullptr);
        QVERIFY(columns != nullptr);
        QVERIFY(templates != nullptr);
        QVERIFY(tabs != nullptr);

        // Verify the Enable Scrolling sidebar toggle is registered on the scrolling group.
        PhosphorControl::PageToggle* toggle = app.pageToggle(QStringLiteral("placement-scrolling:scrolling"));
        QVERIFY(toggle != nullptr);
        QCOMPARE(toggle->accessibleName(), QStringLiteral("Enable Scrolling"));

        // Verify staged edit -> Discard -> edit -> Apply -> Reset workflow.
        QVERIFY(!general->isDirty());
        const int origStep = general->values()->value(QStringLiteral("viewScrollStep")).toInt();
        const int nextStep = origStep == 35 ? 40 : 35;
        general->values()->setProperty("viewScrollStep", nextStep);
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());

        bool modifiedFromDefault = false;
        QVERIFY(QMetaObject::invokeMethod(general, "isModifiedFromDefault", Q_RETURN_ARG(bool, modifiedFromDefault),
                                          Q_ARG(QString, QStringLiteral("viewScrollStep"))));
        QVERIFY(modifiedFromDefault);

        // Discard restores baseline value and clears dirty state.
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QCOMPARE(general->values()->value(QStringLiteral("viewScrollStep")).toInt(), origStep);

        // Edit across General, Columns, and Tabs, then Apply and verify persistence.
        general->values()->setProperty("viewScrollStep", nextStep);
        general->values()->setProperty("centerFocusedColumn", 2);
        general->values()->setProperty("alwaysCenterSingleColumn", true);
        columns->values()->setProperty("columnWidthStep", 15);
        columns->values()->setProperty("defaultColumnDisplay", 1);
        tabs->values()->setProperty("tabIndicatorStyle", 0);
        tabs->values()->setProperty("tabIndicatorPosition", 2);
        tabs->values()->setProperty("tabIndicatorCornerRadius", -1);
        QVERIFY(app.isDirty());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        {
            QFile saved(configPath);
            QVERIFY(saved.open(QIODevice::ReadOnly));
            const QJsonObject doc = QJsonDocument::fromJson(saved.readAll()).object();
            const QJsonObject scrollingObj = doc.value(QStringLiteral("Scrolling")).toObject();
            QCOMPARE(scrollingObj.value(QStringLiteral("Behavior"))
                         .toObject()
                         .value(QStringLiteral("ViewScrollStepPercent"))
                         .toInt(),
                     nextStep);
            QCOMPARE(scrollingObj.value(QStringLiteral("DefaultColumnDisplay")).toInt(), 1);
            QCOMPARE(scrollingObj.value(QStringLiteral("TabIndicator"))
                         .toObject()
                         .value(QStringLiteral("CornerRadius"))
                         .toInt(),
                     -1);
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

        // Preset list editor operations (add, duplicate rejection, remove, floor >= 1).
        QVariantList beforePresets;
        QVERIFY(QMetaObject::invokeMethod(columns, "presetPercents", Q_RETURN_ARG(QVariantList, beforePresets),
                                          Q_ARG(QString, QStringLiteral("presetColumnWidths"))));
        QVERIFY(!beforePresets.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(columns, "addPresetPercent",
                                          Q_ARG(QString, QStringLiteral("presetColumnWidths")), Q_ARG(int, 85)));
        QVariantList afterAdd;
        QVERIFY(QMetaObject::invokeMethod(columns, "presetPercents", Q_RETURN_ARG(QVariantList, afterAdd),
                                          Q_ARG(QString, QStringLiteral("presetColumnWidths"))));
        QCOMPARE(afterAdd.size(), beforePresets.size() + 1);
        QVERIFY(afterAdd.contains(85));
        // Duplicate percentage is ignored.
        QVERIFY(QMetaObject::invokeMethod(columns, "addPresetPercent",
                                          Q_ARG(QString, QStringLiteral("presetColumnWidths")), Q_ARG(int, 85)));
        QVariantList afterDup;
        QVERIFY(QMetaObject::invokeMethod(columns, "presetPercents", Q_RETURN_ARG(QVariantList, afterDup),
                                          Q_ARG(QString, QStringLiteral("presetColumnWidths"))));
        QCOMPARE(afterDup.size(), afterAdd.size());
        // Remove the newly added preset.
        QVERIFY(QMetaObject::invokeMethod(columns, "removePresetAt",
                                          Q_ARG(QString, QStringLiteral("presetColumnWidths")),
                                          Q_ARG(int, static_cast<int>(afterAdd.indexOf(85)))));
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());

        // Reset to defaults resets visible settings while keeping scrollingEnabled intact.
        toggle->requestChecked(false);
        QTRY_VERIFY(!toggle->isChecked());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        general->resetToDefaults();
        QCOMPARE(general->values()->value(QStringLiteral("scrollingEnabled")).toBool(), false);
        QCOMPARE(general->values()->value(QStringLiteral("alwaysCenterSingleColumn")).toBool(), false);

        // Wheel trigger validation and collision detection.
        const QVariant origStepVal = general->values()->value(QStringLiteral("viewScrollStep"));
        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("viewScrollStep")),
                                          Q_ARG(int, 0), Q_ARG(int, static_cast<int>(Qt::ControlModifier)),
                                          Q_ARG(int, 0)));
        QCOMPARE(general->values()->value(QStringLiteral("viewScrollStep")), origStepVal);

        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("wheelFocusTriggers")),
                                          Q_ARG(int, 0), Q_ARG(int, static_cast<int>(Qt::AltModifier)), Q_ARG(int, 0)));
        QVERIFY(QMetaObject::invokeMethod(general, "setTrigger", Q_ARG(QString, QStringLiteral("wheelViewTriggers")),
                                          Q_ARG(int, 0), Q_ARG(int, static_cast<int>(Qt::AltModifier)), Q_ARG(int, 0)));
        QVERIFY(general->property("wheelTriggersCollide").toBool());
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());

        // Template gallery CRUD + import/export + rename + invalid path rejection.
        const QVariantList initialTemplates = templates->property("templates").toList();
        QVERIFY2(!initialTemplates.isEmpty(), "Expected bundled scrolling templates to load");

        QString createdId;
        QVERIFY(QMetaObject::invokeMethod(templates, "createTemplate", Q_RETURN_ARG(QString, createdId),
                                          Q_ARG(QString, QStringLiteral("Studio Strip")),
                                          Q_ARG(QString, QStringLiteral("sixtyForty"))));
        QVERIFY(!createdId.isEmpty());

        bool renamed = false;
        QVERIFY(QMetaObject::invokeMethod(templates, "renameTemplate", Q_RETURN_ARG(bool, renamed),
                                          Q_ARG(QString, createdId), Q_ARG(QString, QStringLiteral("Wide Studio"))));
        QVERIFY(renamed);

        QString dupId;
        QVERIFY(QMetaObject::invokeMethod(templates, "duplicateTemplate", Q_RETURN_ARG(QString, dupId),
                                          Q_ARG(QString, createdId)));
        QVERIFY(!dupId.isEmpty());
        QVERIFY(dupId != createdId);

        const QString exportPath = root.filePath(QStringLiteral("exported-template.json"));
        bool exported = false;
        QVERIFY(QMetaObject::invokeMethod(templates, "exportTemplate", Q_RETURN_ARG(bool, exported),
                                          Q_ARG(QString, createdId), Q_ARG(QString, exportPath)));
        QVERIFY(exported);
        QVERIFY(QFile::exists(exportPath));

        bool imported = false;
        QVERIFY(QMetaObject::invokeMethod(templates, "importTemplate", Q_RETURN_ARG(bool, imported),
                                          Q_ARG(QString, exportPath)));
        QVERIFY(imported);

        bool deleted = false;
        QVERIFY(
            QMetaObject::invokeMethod(templates, "deleteTemplate", Q_RETURN_ARG(bool, deleted), Q_ARG(QString, dupId)));
        QVERIFY(deleted);

        // Font summary includes Italic, Underline, and Strikeout when enabled.
        tabs->values()->setProperty("tabIndicatorFontItalic", true);
        tabs->values()->setProperty("tabIndicatorFontUnderline", true);
        tabs->values()->setProperty("tabIndicatorFontStrikeout", true);
        QString summary;
        QVERIFY(QMetaObject::invokeMethod(tabs, "fontSummary", Q_RETURN_ARG(QString, summary)));
        QVERIFY2(summary.contains(QStringLiteral("Italic")), qPrintable(summary));
        QVERIFY2(summary.contains(QStringLiteral("Underline")), qPrintable(summary));
        QVERIFY2(summary.contains(QStringLiteral("Strikeout")), qPrintable(summary));
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());

        // Non-local URLs and traversal paths are rejected.
        bool badImport = true;
        QVERIFY(QMetaObject::invokeMethod(templates, "importTemplate", Q_RETURN_ARG(bool, badImport),
                                          Q_ARG(QString, QStringLiteral("https://example.com/template.json"))));
        QVERIFY(!badImport);
        bool badExport = true;
        QVERIFY(QMetaObject::invokeMethod(templates, "exportTemplate", Q_RETURN_ARG(bool, badExport),
                                          Q_ARG(QString, createdId), Q_ARG(QString, QStringLiteral("../escape.json"))));
        QVERIFY(!badExport);
    }

    void modeMismatchNotice_missingVsPresentScrollingRuntimeMode()
    {
        // 1. Generic mismatch engine: missing scrolling runtime mode produces a
        // calm passive notice naming placement-scrolling while preserving config.
        const PhosphorPlacementControlCore::ModeMismatchResult missing =
            PhosphorPlacementControlCore::computeModeMismatch({}, {QStringLiteral("placement-scrolling")});
        QVERIFY(missing.hasMismatch());
        QCOMPARE(missing.settingsMissingRuntime, QStringList{QStringLiteral("placement-scrolling")});
        QVERIFY(!missing.noticeText().isEmpty());
        QVERIFY(missing.noticeDetail().contains(QStringLiteral("Saved settings stay intact")));

        // 2. When runtime scrolling mode plugin with SettingsModuleId =
        // "placement-scrolling" is present, mismatch clears completely.
        const PhosphorPlacementControlCore::ModeMismatchResult matched =
            PhosphorPlacementControlCore::computeModeMismatch(
                {PhosphorPlacementControlCore::RuntimeModeEntry{
                    .id = QStringLiteral("scrolling"),
                    .name = QStringLiteral("Scrolling"),
                    .settingsModuleId = QStringLiteral("placement-scrolling"),
                }},
                {QStringLiteral("placement-scrolling")});
        QVERIFY(!matched.hasMismatch());
        QVERIFY(matched.noticeText().isEmpty());
        QVERIFY(matched.noticeDetail().isEmpty());

        // 3. Verify loading placement-scrolling.so registers the passive mismatch
        // notice on ApplicationController when no scrolling runtime plugin is
        // present in the offline seam, and does not touch stored Scrolling keys.
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("mismatch")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
        {
            QFile seed(configPath);
            QVERIFY(seed.open(QIODevice::WriteOnly | QIODevice::Truncate));
            seed.write(R"({
                "Scrolling": { "Enabled": true, "Behavior": { "ViewScrollStepPercent": 33 } }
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        QVERIFY2(!app.notices().isEmpty(), "Expected mode mismatch monitor notice to be registered");

        // Stored Scrolling settings stay intact on disk.
        QFile afterFile(configPath);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        const QJsonObject doc = QJsonDocument::fromJson(afterFile.readAll()).object();
        QCOMPARE(doc.value(QStringLiteral("Scrolling"))
                     .toObject()
                     .value(QStringLiteral("Behavior"))
                     .toObject()
                     .value(QStringLiteral("ViewScrollStepPercent"))
                     .toInt(),
                 33);
    }

    /// The count of a card goes to the catalog, so a language with more than
    /// one plural form gets the form of the number. English has its own text
    /// for one.
    void templateCards_countsUseThePluralForms()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());
        QTemporaryDir root(stagingTemplate(QStringLiteral("scrolling-plurals")));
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));
        const QString pageId = QStringLiteral("placement-scrolling:scrolling-templates");
        QObject* controller = app.registry()->controller(pageId);
        QVERIFY(controller != nullptr);

        QQmlEngine engine;
        QQmlComponent component(&engine, app.registry()->entry(pageId).qmlSource);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> page(component.createWithInitialProperties(
            {{QStringLiteral("controller"), QVariant::fromValue(controller)},
             {QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&app)}}));
        QVERIFY2(page != nullptr, qPrintable(component.errorString()));

        const auto label = [&page](const QString& key, int count) {
            QString text;
            const bool called = QMetaObject::invokeMethod(page.get(), "_summaryLabel", Q_RETURN_ARG(QString, text),
                                                          Q_ARG(QVariant, QVariant(QVariantMap{{key, count}})));
            return called ? text : QStringLiteral("not called");
        };
        const QString columns = QStringLiteral("columnCount");
        const QString widths = QStringLiteral("widthCount");
        QCOMPARE(label(columns, 1), QStringLiteral("1 column"));
        QCOMPARE(label(columns, 2), QStringLiteral("2 columns"));
        // A template without columns shows the number of its widths.
        QCOMPARE(label(columns, 0), QStringLiteral("0 widths"));
        QCOMPARE(label(widths, 1), QStringLiteral("1 width"));
        QCOMPARE(label(widths, 2), QStringLiteral("2 widths"));

        PluralFormsTranslator translator("ScrollingTemplatesPage");
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const auto removeTranslator = qScopeGuard([&translator] {
            QCoreApplication::removeTranslator(&translator);
        });
        QCOMPARE(label(columns, 2), QStringLiteral("few: 2 columns"));
        QCOMPARE(label(columns, 5), QStringLiteral("many: 5 columns"));
        QCOMPARE(label(widths, 2), QStringLiteral("few: 2 widths"));
        QCOMPARE(label(widths, 5), QStringLiteral("many: 5 widths"));
    }

    void newTemplateDialog_returnKeyCreatesExactlyOneTemplate()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        auto* templates = app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-templates"));
        QVERIFY(templates != nullptr);
        const QUrl templatesUrl =
            app.registry()->entry(QStringLiteral("placement-scrolling:scrolling-templates")).qmlSource;
        QVERIFY(templatesUrl.isValid());

        QQmlEngine engine;
        QQmlComponent component(&engine, templatesUrl);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("controller"), QVariant::fromValue(templates));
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

        auto* popup = pageItem->findChild<QObject*>(QStringLiteral("newTemplatePopup"));
        auto* card = pageItem->findChild<QObject*>(QStringLiteral("newTemplateCard"));
        auto* nameField = pageItem->findChild<QQuickItem*>(QStringLiteral("newTemplateNameField"));
        QVERIFY(popup != nullptr);
        QVERIFY(card != nullptr);
        QVERIFY(nameField != nullptr);

        const int beforeCount = templates->property("templates").toList().size();

        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        nameField->forceActiveFocus();
        QTRY_VERIFY(nameField->hasActiveFocus());

        QSignalSpy acceptedSpy(card, SIGNAL(accepted()));
        QVERIFY(nameField->setProperty("text", QStringLiteral("Return Key Template")));
        QCOMPARE(nameField->property("text").toString(), QStringLiteral("Return Key Template"));

        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_VERIFY(!popup->property("opened").toBool());
        QTest::qWait(50);

        const int afterCount = templates->property("templates").toList().size();
        QCOMPARE(afterCount, beforeCount + 1);
        QCOMPARE(acceptedSpy.count(), 1);
        window.hide();
    }

    void offscreenSoftwareRender_allFourPagesLightAndDark()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("render")));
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        auto* general = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-general")));
        auto* columns = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-columns")));
        auto* templates = app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-templates"));
        auto* tabs = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-tabs")));
        QVERIFY(general != nullptr);
        QVERIFY(columns != nullptr);
        QVERIFY(templates != nullptr);
        QVERIFY(tabs != nullptr);

        // Seed realistic modified state and one user template so screenshots show
        // per-row reset indicators, active sections, and Included + Mine cards.
        general->values()->setProperty("centerFocusedColumn", 2);
        general->values()->setProperty("viewScrollStep", 30);
        columns->values()->setProperty("defaultColumnDisplay", 1);
        columns->values()->setProperty("columnWidthStep", 15);
        tabs->values()->setProperty("tabIndicatorStyle", 0);
        tabs->values()->setProperty("tabIndicatorPosition", 2);

        QString customId;
        QVERIFY(QMetaObject::invokeMethod(templates, "createTemplate", Q_RETURN_ARG(QString, customId),
                                          Q_ARG(QString, QStringLiteral("Wide and side")),
                                          Q_ARG(QString, QStringLiteral("sixtyForty"))));
        QVERIFY(!customId.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(templates, "setDefaultTemplate", Q_ARG(QString, customId)));

        QQmlEngine engine;
        const QString shotDir = qEnvironmentVariable("PHASE5C_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
        }

        const auto renderPage = [&](const QUrl& pageUrl, QObject* pageController, bool dark, const QString& fileName) {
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

            if (fileName.startsWith(QLatin1String("scrolling-templates-"))) {
                QQuickItem* firstPreview = nullptr;
                auto findPreview = [&firstPreview](auto& self, QQuickItem* node) -> void {
                    if (node == nullptr || firstPreview != nullptr) {
                        return;
                    }
                    if (node->objectName() == QLatin1String("templateCardPreview")) {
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
                int zoneCount = 0;
                for (const QQuickItem* child : firstPreview->childItems()) {
                    // Check the Rectangle zone panes (ignore strip axis chevron Icons at the outer edge).
                    if (child->inherits("QQuickRectangle") && child->width() > 0.0 && child->height() > 0.0) {
                        minLeft = qMin(minLeft, child->x());
                        maxRight = qMax(maxRight, child->x() + child->width());
                        ++zoneCount;
                    }
                }
                QVERIFY2(zoneCount > 0, "Expected at least one zone pane in templateCardPreview");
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

        const QUrl generalUrl =
            app.registry()->entry(QStringLiteral("placement-scrolling:scrolling-general")).qmlSource;
        const QUrl columnsUrl =
            app.registry()->entry(QStringLiteral("placement-scrolling:scrolling-columns")).qmlSource;
        const QUrl templatesUrl =
            app.registry()->entry(QStringLiteral("placement-scrolling:scrolling-templates")).qmlSource;
        const QUrl tabsUrl = app.registry()->entry(QStringLiteral("placement-scrolling:scrolling-tabs")).qmlSource;
        QVERIFY(generalUrl.isValid());
        QVERIFY(columnsUrl.isValid());
        QVERIFY(templatesUrl.isValid());
        QVERIFY(tabsUrl.isValid());

        renderPage(generalUrl, general, true, QStringLiteral("scrolling-general-dark.png"));
        renderPage(generalUrl, general, false, QStringLiteral("scrolling-general-light.png"));
        renderPage(columnsUrl, columns, true, QStringLiteral("scrolling-columns-dark.png"));
        renderPage(columnsUrl, columns, false, QStringLiteral("scrolling-columns-light.png"));
        renderPage(templatesUrl, templates, true, QStringLiteral("scrolling-templates-dark.png"));
        renderPage(templatesUrl, templates, false, QStringLiteral("scrolling-templates-light.png"));
        renderPage(tabsUrl, tabs, true, QStringLiteral("scrolling-tabs-dark.png"));
        renderPage(tabsUrl, tabs, false, QStringLiteral("scrolling-tabs-light.png"));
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        // New placement-scrolling pages are registered.
        auto* scrollingGeneral = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-general")));
        auto* scrollingColumns = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-columns")));
        auto* scrollingTemplates =
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-templates"));
        auto* scrollingTabs = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-tabs")));
        QVERIFY(scrollingGeneral != nullptr);
        QVERIFY(scrollingColumns != nullptr);
        QVERIFY(scrollingTemplates != nullptr);
        QVERIFY(scrollingTabs != nullptr);

        // Superseded legacy scrolling pages were omitted by placement.so.
        const QStringList omitted = host.omittedPages(QStringLiteral("placement"));
        QVERIFY(omitted.contains(QStringLiteral("placement:scrolling-simple")));
        QVERIFY(omitted.contains(QStringLiteral("placement:scrolling-columns")));
        QVERIFY(omitted.contains(QStringLiteral("placement:scrolling-templates")));
        QVERIFY(omitted.contains(QStringLiteral("placement:scrolling-tabs")));
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     app.registry()->controller(QStringLiteral("placement:scrolling-simple"))),
                 nullptr);
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     app.registry()->controller(QStringLiteral("placement:scrolling-columns"))),
                 nullptr);
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     app.registry()->controller(QStringLiteral("placement:scrolling-tabs"))),
                 nullptr);
        // scrolling-templates is a PageController (not ConfigPageController); verify its
        // registry entry is only the host's omission placeholder (no real template list).
        auto* omittedTemplates = app.registry()->controller(QStringLiteral("placement:scrolling-templates"));
        QVERIFY(omittedTemplates == nullptr
                || omittedTemplates->metaObject()->className()
                    == QByteArrayLiteral("PhosphorControl::ModuleHostPlaceholderPage"));

        // Transition and consolidated pages remain reachable.
        QVERIFY(app.registry()->controller(QStringLiteral("placement:scrolling-window")) != nullptr);
        QVERIFY(app.registry()->controller(QStringLiteral("placement:scrolling-zoneselector")) != nullptr);
        QVERIFY(app.registry()->controller(QStringLiteral("placement:priority")) != nullptr);
        QVERIFY(app.registry()->controller(QStringLiteral("placement:shortcuts")) != nullptr);

        // Only placement-scrolling owns the Scrolling toggle (no duplicate on placement:scrolling).
        QVERIFY(app.pageToggle(QStringLiteral("placement-scrolling:scrolling")) != nullptr);
        QCOMPARE(app.pageToggle(QStringLiteral("placement:scrolling")), nullptr);

        // Standalone Scrolling group (Order 70) sorts ahead of legacy transition
        // group (Order 71) inside @category/window-management even when
        // placement.so loaded first.
        {
            const auto children = app.registry()->childPages(QStringLiteral("@category/window-management"));
            int standaloneIdx = -1;
            int legacyIdx = -1;
            for (int i = 0; i < children.size(); ++i) {
                if (children.at(i).id == QLatin1String("placement-scrolling:scrolling")) {
                    standaloneIdx = i;
                } else if (children.at(i).id == QLatin1String("placement:scrolling")) {
                    legacyIdx = i;
                }
            }
            QVERIFY(standaloneIdx >= 0);
            QVERIFY(legacyIdx >= 0);
            QVERIFY2(
                standaloneIdx < legacyIdx,
                qPrintable(QStringLiteral("Expected placement-scrolling:scrolling (%1) before placement:scrolling (%2)")
                               .arg(standaloneIdx)
                               .arg(legacyIdx)));
        }

        // placement.so's LayoutsSearchProvider skips scrolling templates when placement-scrolling owns them.
        for (const PhosphorControl::ISearchProvider* provider : host.searchProviders(QStringLiteral("placement"))) {
            const QVector<PhosphorControl::SearchEntry> entries = provider->searchEntries();
            for (const PhosphorControl::SearchEntry& entry : entries) {
                QVERIFY2(
                    entry.pageId != QLatin1String("placement:scrolling-templates"),
                    qPrintable(QStringLiteral("Unexpected duplicate scrolling template search entry: ") + entry.title));
            }
        }

        // Shared Settings instance: editing viewScrollStep in placement-scrolling
        // immediately reflects in placement:scrolling-window and applies cleanly.
        auto* legacyWindow = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement:scrolling-window")));
        QVERIFY(legacyWindow != nullptr);

        scrollingGeneral->values()->setProperty("viewScrollStep", 42);
        QTRY_COMPARE(legacyWindow->values()->value(QStringLiteral("scrollingViewScrollStep")).toInt(), 42);

        app.applyAll();
        QTRY_VERIFY(!app.isDirty());
        QCOMPARE(scrollingGeneral->values()->value(QStringLiteral("viewScrollStep")).toInt(), 42);
        QCOMPARE(legacyWindow->values()->value(QStringLiteral("scrollingViewScrollStep")).toInt(), 42);

        // Cross-module Discard / toggle-off consistency:
        // Editing a remaining scrolling page owned by placement.so makes
        // placement-scrolling's Scrolling toggle warn before disabling and discard
        // that pending edit when toggled off.
        PhosphorControl::PageToggle* toggle = app.pageToggle(QStringLiteral("placement-scrolling:scrolling"));
        QVERIFY(toggle != nullptr);
        if (!toggle->isChecked()) {
            toggle->requestChecked(true);
            QTRY_VERIFY(toggle->isChecked());
            app.applyAll();
            QTRY_VERIFY(!app.isDirty());
        }

        QString flippedAnchor;
        bool origBool = false;
        for (const QString& anchor : legacyWindow->anchors()) {
            const QVariant val = legacyWindow->values()->value(anchor);
            if (val.typeId() == QMetaType::Bool) {
                flippedAnchor = anchor;
                origBool = val.toBool();
                legacyWindow->values()->setProperty(anchor.toUtf8().constData(), !origBool);
                break;
            }
        }
        QVERIFY(!flippedAnchor.isEmpty());
        QTRY_VERIFY(!toggle->uncheckConfirmation().isEmpty());

        toggle->requestChecked(false);
        QTRY_VERIFY(!toggle->isChecked());
        QCOMPARE(legacyWindow->values()->value(flippedAnchor).toBool(), origBool);
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
    }

    void coexistence_legacyScrollingWindowHidesDuplicatesAndFallbackShowsThem()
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
                            QUrl(QStringLiteral("qrc:/test/ScrollingDedupHost.qml")));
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

        // 1. Coexistence: placement.so + placement-scrolling.so (no snapping/tiling).
        {
            const QString modulesDir = stagedCoexistenceDir();
            QVERIFY(!modulesDir.isEmpty());
            QTemporaryDir root(stagingTemplate(QStringLiteral("scrolling-dedup-on")));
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
            QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

            auto* legacyWindow = app.registry()->controller(QStringLiteral("placement:scrolling-window"));
            auto* legacySnapping = app.registry()->controller(QStringLiteral("placement:snapping-overlay-behavior"));
            QVERIFY(legacyWindow != nullptr);
            QVERIFY(legacySnapping != nullptr);

            // Module presence flags are independent per mode.
            QCOMPARE(legacyWindow->property("hasStandaloneScrollingModule").toBool(), true);
            QCOMPARE(legacyWindow->property("hasStandaloneSnappingModule").toBool(), false);
            QCOMPARE(legacyWindow->property("hasStandaloneTilingModule").toBool(), false);
            QCOMPARE(legacySnapping->property("hasStandaloneScrollingModule").toBool(), true);
            QCOMPARE(legacySnapping->property("hasStandaloneSnappingModule").toBool(), false);

            // Search providers omit scrolling fallback entries when placement-scrolling is present
            // (emitting only the trimmed "Focus" section header for scrollingFocus), while keeping
            // snapping fallback entries (since placement-snapping is absent).
            int snappingFallbackCount = 0;
            int scrollingWindowProviderCount = 0;
            for (const PhosphorControl::ISearchProvider* provider : host.searchProviders(QStringLiteral("placement"))) {
                for (const PhosphorControl::SearchEntry& entry : provider->searchEntries()) {
                    if (entry.pageId == QLatin1String("placement:scrolling-window")) {
                        QCOMPARE(entry.anchor, QStringLiteral("scrollingFocus"));
                        QCOMPARE(entry.kind, PhosphorControl::SearchEntry::Kind::Section);
                        QCOMPARE(entry.title, QStringLiteral("Focus"));
                        QVERIFY(entry.keywords.isEmpty());
                        ++scrollingWindowProviderCount;
                    }
                    if (entry.pageId == QLatin1String("placement:snapping-overlay-behavior")
                        || entry.pageId == QLatin1String("placement:snapping-window-behavior")) {
                        ++snappingFallbackCount;
                    }
                }
            }
            QCOMPARE(scrollingWindowProviderCount, 1);
            QCOMPARE(snappingFallbackCount, 10);

            // Combined static + dynamic SearchController index yields zero duplicate
            // hits for scrolling fallback entries while exposing scrollingFocus as "Focus".
            auto searchHitsFor = [&](const QString& query, const QString& pageId, const QString& anchor,
                                     QString* matchedTitle = nullptr) {
                search.setQuery(query);
                int hits = 0;
                for (const QVariant& v : search.results()) {
                    const QVariantMap m = v.toMap();
                    if (m.value(QStringLiteral("pageId")).toString() == pageId
                        && m.value(QStringLiteral("anchor")).toString() == anchor) {
                        if (matchedTitle != nullptr) {
                            *matchedTitle = m.value(QStringLiteral("title")).toString();
                        }
                        ++hits;
                    }
                }
                return hits;
            };
            QCOMPARE(searchHitsFor(QStringLiteral("Link columns on side drop"),
                                   QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingDropSideLinks")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Trigger width"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingDragScrollTriggerWidth")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Center short columns"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingCenterShortColumns")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("View scroll step"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingViewScrollStep")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Strip direction"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("stripDirection")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Scroll the strip with the mouse wheel"),
                                   QStringLiteral("placement:scrolling-window"), QStringLiteral("wheelFocusEnabled")),
                     0);
            QCOMPARE(searchHitsFor(QStringLiteral("Focus and view"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingFocus")),
                     0);
            QString focusTitle;
            QCOMPARE(searchHitsFor(QStringLiteral("Focus"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingFocus"), &focusTitle),
                     1);
            QCOMPARE(focusTitle, QStringLiteral("Focus"));
            QCOMPARE(searchHitsFor(QStringLiteral("Focus new windows"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingFocusNewWindows")),
                     1);

            QQmlEngine engine;
            QQuickWindow win;
            QQuickItem* page =
                loadPageInWindow(engine, app.registry()->entry(QStringLiteral("placement:scrolling-window")).qmlSource,
                                 legacyWindow, &app, win);
            QVERIFY(page != nullptr);

            // Whole duplicated cards and individual duplicated rows are hidden.
            for (const QString& hidden :
                 {QStringLiteral("row_scrollingDropSideLinks"), QStringLiteral("sectionScrollingDragScroll"),
                  QStringLiteral("row_scrollingGroupSameAppAsTabs"), QStringLiteral("row_scrollingCenterShortColumns"),
                  QStringLiteral("row_scrollingColumnWidthStep"), QStringLiteral("row_scrollingWindowHeightStep"),
                  QStringLiteral("row_scrollingViewScrollStep"), QStringLiteral("sectionStripDirection"),
                  QStringLiteral("row_centerFocusedColumn"), QStringLiteral("row_alwaysCenterSingleColumn"),
                  QStringLiteral("row_cropStraddlers"), QStringLiteral("row_wheelFocusEnabled"),
                  QStringLiteral("wheelCollisionMessage"), QStringLiteral("row_wheelFocusTriggers"),
                  QStringLiteral("row_wheelViewTriggers"), QStringLiteral("row_wheelFocusInverted")}) {
                QQuickItem* item = findItem(page, hidden);
                QVERIFY2(item != nullptr, qPrintable(hidden));
                QVERIFY2(!item->isVisible(), qPrintable(QStringLiteral("Expected hidden: ") + hidden));
            }

            // Non-duplicated cards and rows stay visible and non-empty.
            for (const QString& shown :
                 {QStringLiteral("sectionScrollingTriggers"), QStringLiteral("row_scrollingAlwaysReinsertOnDrag"),
                  QStringLiteral("row_scrollingHoldToReinsert"), QStringLiteral("row_scrollingTriggersToggleMode"),
                  QStringLiteral("row_scrollingReleaseGracePeriod"), QStringLiteral("sectionScrollingDropIndicator"),
                  QStringLiteral("sectionScrollingWindowHandling"), QStringLiteral("row_scrollingNewWindowPlacement"),
                  QStringLiteral("row_scrollingSmartGaps"), QStringLiteral("row_scrollingRespectMinimumSize"),
                  QStringLiteral("row_scrollingRestoreStripsOnLogin"),
                  QStringLiteral("row_scrollingRestoreFloatedOnLogin"),
                  QStringLiteral("row_scrollingKeepFloatingAbove"), QStringLiteral("row_scrollingStickyWindows"),
                  QStringLiteral("sectionScrollingFocus"), QStringLiteral("row_scrollingFocusNewWindows"),
                  QStringLiteral("row_scrollingFocusFollowsMouse"),
                  QStringLiteral("row_scrollingFocusFollowsMouseMaxScroll")}) {
                QQuickItem* item = findItem(page, shown);
                QVERIFY2(item != nullptr, qPrintable(shown));
                QVERIFY2(item->isVisible(), qPrintable(QStringLiteral("Expected visible: ") + shown));
                QVERIFY2(item->height() > 0.0, qPrintable(QStringLiteral("Expected non-empty height: ") + shown));
            }

            // First visible rows in trimmed cards sit at y == 0 (no stray top divider).
            QQuickItem* focusSection = findItem(page, QStringLiteral("sectionScrollingFocus"));
            QVERIFY(focusSection != nullptr);
            QCOMPARE(focusSection->property("text").toString(), QStringLiteral("Focus"));
            QQuickItem* focusNewRow = findItem(page, QStringLiteral("row_scrollingFocusNewWindows"));
            QVERIFY(focusNewRow != nullptr);
            QCOMPARE(focusNewRow->y(), 0.0);
            QQuickItem* newWinRow = findItem(page, QStringLiteral("row_scrollingNewWindowPlacement"));
            QVERIFY(newWinRow != nullptr);
            QCOMPARE(newWinRow->y(), 0.0);
            win.hide();
        }

        // 2. Fallback: placement.so alone (no placement-scrolling.so).
        {
            QTemporaryDir stagingDir(stagingTemplate(QStringLiteral("scrolling-dedup-off-mod")));
            QVERIFY(stagingDir.isValid());
            const QString controlDir = stagingDir.filePath(QStringLiteral("control"));
            QVERIFY(QDir().mkpath(controlDir));
            QVERIFY(stagePlugin(QStringLiteral(P_MODULE_PLUGIN), controlDir + QStringLiteral("/placement.so")));

            QTemporaryDir root(stagingTemplate(QStringLiteral("scrolling-dedup-off")));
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

            auto* legacyWindow = app.registry()->controller(QStringLiteral("placement:scrolling-window"));
            QVERIFY(legacyWindow != nullptr);
            QCOMPARE(legacyWindow->property("hasStandaloneScrollingModule").toBool(), false);

            auto searchHitsFor = [&](const QString& query, const QString& pageId, const QString& anchor,
                                     QString* matchedTitle = nullptr) {
                search.setQuery(query);
                int hits = 0;
                for (const QVariant& v : search.results()) {
                    const QVariantMap m = v.toMap();
                    if (m.value(QStringLiteral("pageId")).toString() == pageId
                        && m.value(QStringLiteral("anchor")).toString() == anchor) {
                        if (matchedTitle != nullptr) {
                            *matchedTitle = m.value(QStringLiteral("title")).toString();
                        }
                        ++hits;
                    }
                }
                return hits;
            };
            QCOMPARE(searchHitsFor(QStringLiteral("Link columns on side drop"),
                                   QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingDropSideLinks")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Trigger width"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingDragScrollTriggerWidth")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Center short columns"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingCenterShortColumns")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Strip direction"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("stripDirection")),
                     1);
            QCOMPARE(searchHitsFor(QStringLiteral("Scroll the strip with the mouse wheel"),
                                   QStringLiteral("placement:scrolling-window"), QStringLiteral("wheelFocusEnabled")),
                     1);
            QString focusAndViewTitle;
            QCOMPARE(searchHitsFor(QStringLiteral("Focus and view"), QStringLiteral("placement:scrolling-window"),
                                   QStringLiteral("scrollingFocus"), &focusAndViewTitle),
                     1);
            QCOMPARE(focusAndViewTitle, QStringLiteral("Focus and view"));

            QQmlEngine engine;
            QQuickWindow win;
            QQuickItem* page =
                loadPageInWindow(engine, app.registry()->entry(QStringLiteral("placement:scrolling-window")).qmlSource,
                                 legacyWindow, &app, win);
            QVERIFY(page != nullptr);

            for (const QString& shown :
                 {QStringLiteral("row_scrollingDropSideLinks"), QStringLiteral("sectionScrollingDragScroll"),
                  QStringLiteral("row_scrollingDragScrollTriggerWidth"),
                  QStringLiteral("row_scrollingDragScrollDelayMs"), QStringLiteral("row_scrollingDragScrollMaxSpeed"),
                  QStringLiteral("row_scrollingGroupSameAppAsTabs"), QStringLiteral("row_scrollingCenterShortColumns"),
                  QStringLiteral("row_scrollingColumnWidthStep"), QStringLiteral("row_scrollingWindowHeightStep"),
                  QStringLiteral("row_scrollingViewScrollStep"), QStringLiteral("sectionStripDirection"),
                  QStringLiteral("row_stripAxis"), QStringLiteral("row_centerFocusedColumn"),
                  QStringLiteral("row_alwaysCenterSingleColumn"), QStringLiteral("row_cropStraddlers"),
                  QStringLiteral("row_wheelFocusEnabled"), QStringLiteral("row_wheelFocusTriggers"),
                  QStringLiteral("row_wheelViewTriggers"), QStringLiteral("row_wheelFocusInverted")}) {
                QQuickItem* item = findItem(page, shown);
                QVERIFY2(item != nullptr, qPrintable(shown));
                QVERIFY2(item->isVisible(), qPrintable(QStringLiteral("Expected fallback visible: ") + shown));
            }
            QQuickItem* focusSection = findItem(page, QStringLiteral("sectionScrollingFocus"));
            QVERIFY(focusSection != nullptr);
            QCOMPARE(focusSection->property("text").toString(), QStringLiteral("Focus and view"));
            win.hide();
        }
    }

    void coexistence_scrollingLoadedBeforePlacementAndSimultaneousControllers()
    {
        const QString modulesDir = stagedCoexistenceDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("reverse-dual")));
        QVERIFY(root.isValid());
        const QString redirectA = root.filePath(QStringLiteral("config-a"));
        const QString redirectB = root.filePath(QStringLiteral("config-b"));

        // Controller A loads placement-scrolling BEFORE placement.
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
        QVERIFY2(hostA.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));
        QVERIFY2(hostA.loadModule(QStringLiteral("placement"), &error), qPrintable(error));

        QCOMPARE(appA.pageToggle(QStringLiteral("placement:scrolling")), nullptr);
        QVERIFY(appA.pageToggle(QStringLiteral("placement-scrolling:scrolling")) != nullptr);
        const QStringList omittedA = hostA.omittedPages(QStringLiteral("placement"));
        QVERIFY(omittedA.contains(QStringLiteral("placement:scrolling-simple")));
        QVERIFY(omittedA.contains(QStringLiteral("placement:scrolling-columns")));
        QVERIFY(omittedA.contains(QStringLiteral("placement:scrolling-templates")));
        QVERIFY(omittedA.contains(QStringLiteral("placement:scrolling-tabs")));
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     appA.registry()->controller(QStringLiteral("placement:scrolling-columns"))),
                 nullptr);

        auto* generalA = qobject_cast<PhosphorControl::ConfigPageController*>(
            appA.registry()->controller(QStringLiteral("placement-scrolling:scrolling-general")));
        auto* legacyWindowA = qobject_cast<PhosphorControl::ConfigPageController*>(
            appA.registry()->controller(QStringLiteral("placement:scrolling-window")));
        QVERIFY(generalA != nullptr);
        QVERIFY(legacyWindowA != nullptr);

        generalA->values()->setProperty("viewScrollStep", 37);
        QTRY_COMPARE(legacyWindowA->values()->value(QStringLiteral("scrollingViewScrollStep")).toInt(), 37);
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

        QVERIFY2(hostB.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));
        QVERIFY2(hostB.loadModule(QStringLiteral("placement"), &error), qPrintable(error));

        auto* generalB = qobject_cast<PhosphorControl::ConfigPageController*>(
            appB.registry()->controller(QStringLiteral("placement-scrolling:scrolling-general")));
        QVERIFY(generalB != nullptr);
        QVERIFY(generalB != generalA);

        generalB->values()->setProperty("viewScrollStep", 22);
        QTRY_VERIFY(appB.isDirty());
        QVERIFY(!appA.isDirty());
        QCOMPARE(generalA->values()->value(QStringLiteral("viewScrollStep")).toInt(), 37);
        QCOMPARE(generalB->values()->value(QStringLiteral("viewScrollStep")).toInt(), 22);

        appB.discardAll();
        QTRY_VERIFY(!appB.isDirty());
    }

    void assignToScreen_liveIpcPayloadUsesTemplateKey()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("ipc-assign")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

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

        FakeScrollingPlacementTarget placementTarget;
        FakeScrollingScreensTarget screensTarget;
        PhosphorPlacementIpc::ScreenInfo scr;
        scr.screen = QStringLiteral("DP-1");
        scr.output = QStringLiteral("DP-1");
        scr.name = QStringLiteral("Primary Monitor");
        screensTarget.screens.append(scr);
        FakeScrollingAssignmentsTarget assignmentsTarget;

        FakeScrollingLayoutsTarget layoutsTarget;
        FakeScrollingModesTarget modesTarget;
        PhosphorIpc::IpcRouter router;
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Placement), &placementTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Layouts), &layoutsTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Modes), &modesTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Screens), &screensTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Assignments), &assignmentsTarget));
        QTemporaryDir sockDir;
        QVERIFY(sockDir.isValid());
        const QString socketPath = sockDir.filePath(QStringLiteral("p.sock"));
        QVERIFY(router.start(socketPath));
        const auto stopRouter = qScopeGuard([&router] {
            router.stop();
        });

        auto backend = PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);
        QVERIFY(backend != nullptr);

        PhosphorPlacementControlCore::ResolvedPlacementHost resolved;
        resolved.source = PhosphorPlacementControlCore::ResolvedPlacementHost::Source::LegacyHost;
        resolved.configPath = configPath;
        resolved.socketPath = socketPath;

        PhosphorControl::ApplicationController app;
        auto session = PhosphorPlacementControlCore::PlacementControlSession::acquire(&app, resolved, backend.get());
        QVERIFY(session != nullptr);

        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        QTRY_VERIFY_WITH_TIMEOUT(session->ipcClient()->isConnected(), 3000);

        auto* templates = app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-templates"));
        QVERIFY(templates != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(templates->property("screens").toStringList().contains(QStringLiteral("DP-1")), 3000);

        QString createdId;
        QVERIFY(QMetaObject::invokeMethod(templates, "createTemplate", Q_RETURN_ARG(QString, createdId),
                                          Q_ARG(QString, QStringLiteral("IPC Assign Template")),
                                          Q_ARG(QString, QStringLiteral("halves"))));
        QVERIFY(!createdId.isEmpty());

        QVERIFY(QMetaObject::invokeMethod(templates, "assignToScreen", Q_ARG(QString, createdId),
                                          Q_ARG(QString, QStringLiteral("DP-1"))));
        QTRY_COMPARE_WITH_TIMEOUT(assignmentsTarget.applyCount, 1, 3000);
        QCOMPARE(assignmentsTarget.lastSessionOnly, false);
        QCOMPARE(assignmentsTarget.lastChanges.size(), 1);
        const QJsonObject change = assignmentsTarget.lastChanges.at(0).toObject();
        QCOMPARE(change.value(QStringLiteral("screen")).toString(), QStringLiteral("DP-1"));
        QCOMPARE(change.value(QStringLiteral("mode")).toString(), QStringLiteral("scrolling"));
        QCOMPARE(change.value(QStringLiteral("template")).toString(), createdId);
        QVERIFY2(!change.contains(QStringLiteral("layout")),
                 "Scrolling assignment IPC payload must send 'template', not 'layout'");
    }

    void perScreenBaseline_reloadPreservingLocalEditsAndAliasDiscard()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("perscreen-baseline")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        FakeScrollingPlacementTarget placementTarget;
        FakeScrollingScreensTarget screensTarget;
        PhosphorPlacementIpc::ScreenInfo scr1;
        scr1.screen = QStringLiteral("DP-1");
        scr1.output = QStringLiteral("DP-1");
        scr1.name = QStringLiteral("Display 1");
        PhosphorPlacementIpc::ScreenInfo scr2;
        scr2.screen = QStringLiteral("HDMI-A-1");
        scr2.output = QStringLiteral("HDMI-A-1");
        scr2.name = QStringLiteral("Display 2");
        screensTarget.screens = {scr1, scr2};
        FakeScrollingAssignmentsTarget assignmentsTarget;

        FakeScrollingLayoutsTarget layoutsTarget;
        FakeScrollingModesTarget modesTarget;
        PhosphorIpc::IpcRouter router;
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Placement), &placementTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Layouts), &layoutsTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Modes), &modesTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Screens), &screensTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Assignments), &assignmentsTarget));
        QTemporaryDir sockDir;
        QVERIFY(sockDir.isValid());
        const QString socketPath = sockDir.filePath(QStringLiteral("p.sock"));
        QVERIFY(router.start(socketPath));
        const auto stopRouter = qScopeGuard([&router] {
            router.stop();
        });

        auto backend = PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);
        QVERIFY(backend != nullptr);

        PhosphorPlacementControlCore::ResolvedPlacementHost resolved;
        resolved.source = PhosphorPlacementControlCore::ResolvedPlacementHost::Source::LegacyHost;
        resolved.configPath = configPath;
        resolved.socketPath = socketPath;

        PhosphorControl::ApplicationController app;
        auto session = PhosphorPlacementControlCore::PlacementControlSession::acquire(&app, resolved, backend.get());
        QVERIFY(session != nullptr);
        PhosphorEngineRuntime::Settings* settings = session->ensureSettings();
        QVERIFY(settings != nullptr);

        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(session->ipcClient()->isConnected(), 3000);

        auto* general = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-general")));
        auto* columns = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-columns")));
        QVERIFY(general != nullptr);
        QVERIFY(columns != nullptr);

        QTRY_VERIFY_WITH_TIMEOUT(general->property("screenItems").toList().size() == 2, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(columns->property("screenItems").toList().size() == 2, 3000);

        // (a) Stage local per-screen axis & sizing edits on DP-1, then externally update config.json
        //     and call reloadPreservingLocalEdits(): edits must stay dirty and Discard must revert to
        //     the external baseline (not the stale pre-reload baseline).
        general->setProperty("selectedScreen", QStringLiteral("DP-1"));
        QVERIFY(QMetaObject::invokeMethod(general, "setEffectiveStripAxis", Q_ARG(int, 1)));
        columns->setProperty("selectedScreen", QStringLiteral("DP-1"));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultColumnDisplay")), Q_ARG(QVariant, 1)));
        QVERIFY(general->isDirty());
        QVERIFY(columns->isDirty());

        {
            QFile ext(configPath);
            QVERIFY(ext.open(QIODevice::WriteOnly | QIODevice::Truncate));
            ext.write(R"({
                "PerScreen": {
                    "Scrolling": {
                        "DP-1": { "StripAxis": 0, "DefaultColumnDisplay": 0 },
                        "HDMI-A-1": { "StripAxis": 1, "DefaultColumnDisplay": 1 }
                    }
                }
            })");
        }
        settings->reloadPreservingLocalEdits();

        // Local edits on DP-1 survived reload and remain dirty; HDMI-A-1 adopted disk values.
        QVERIFY(general->isDirty());
        QVERIFY(columns->isDirty());
        QCOMPARE(settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"))
                     .value(QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis))
                     .toInt(),
                 1);
        QCOMPARE(settings->getPerScreenScrollingSettings(QStringLiteral("HDMI-A-1"))
                     .value(QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis))
                     .toInt(),
                 1);

        // Discard reverts DP-1 to the external baseline (0) and leaves HDMI-A-1 untouched (1).
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QVERIFY(!general->isDirty());
        QVERIFY(!columns->isDirty());
        QCOMPARE(settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"))
                     .value(QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis))
                     .toInt(),
                 0);
        QCOMPARE(settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"))
                     .value(QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnDisplay))
                     .toInt(),
                 0);
        QCOMPARE(settings->getPerScreenScrollingSettings(QStringLiteral("HDMI-A-1"))
                     .value(QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis))
                     .toInt(),
                 1);

        // (b) Connector-vs-EDID alias discard & rename baseline tracking.
        //     Exercise Settings::renamePerScreenSettings() so memberBaseAfterRenames() maps
        //     old screen IDs onto canonical/renamed keys across edit + Discard.
        settings->renamePerScreenSettings(QStringLiteral("DP-1"), QStringLiteral("Acme:DisplayA:1001"));
        QVERIFY(!settings->hasUnsavedPerScreenScrollingAxisEdits());
        QVERIFY(!settings->hasUnsavedPerScreenScrollingSizingEdits());

        settings->setPerScreenScrollingSetting(
            QStringLiteral("Acme:DisplayA:1001"),
            QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis), 1);
        QVERIFY(settings->hasUnsavedPerScreenScrollingAxisEdits());
        QVERIFY(general->isDirty());
        general->discard();
        QVERIFY(!settings->hasUnsavedPerScreenScrollingAxisEdits());
        QVERIFY(!general->isDirty());
        QCOMPARE(settings->getPerScreenScrollingSettings(QStringLiteral("Acme:DisplayA:1001"))
                     .value(QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis))
                     .toInt(),
                 0);

        // If the primary QScreen exposes a connector name under this QPA, also test live
        // connector -> EDID alias canonicalization through ScreenIdentity's EDID cache.
        if (const QScreen* primary = QGuiApplication::primaryScreen(); primary != nullptr && !primary->name().isEmpty()
            && PhosphorScreens::ScreenIdentity::isConnectorName(primary->name())) {
            const QString connector = primary->name();
            const auto resetIdentity = qScopeGuard([] {
                PhosphorScreens::ScreenIdentity::reset();
            });
            PhosphorScreens::ScreenIdentity::reset();
            PhosphorIdentity::ScreenId::detail::edidSerialCache().insert(connector, QStringLiteral("554433"));
            const QString edidId = PhosphorEngineRuntime::Settings::canonicalPerScreenKey(connector);
            QVERIFY(edidId != connector);

            settings->setPerScreenScrollingSetting(
                edidId, QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis), 0);
            QVERIFY(settings->save());
            QVERIFY(!settings->hasUnsavedPerScreenScrollingAxisEdits());

            // Edit using the connector alias, then discard — must cleanly revert the EDID entry.
            settings->setPerScreenScrollingSetting(
                connector, QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis), 1);
            QVERIFY(settings->hasUnsavedPerScreenScrollingAxisEdits());
            QVERIFY(general->isDirty());
            general->discard();
            QVERIFY(!settings->hasUnsavedPerScreenScrollingAxisEdits());
            QVERIFY(!general->isDirty());
            QCOMPARE(settings->getPerScreenScrollingSettings(edidId)
                         .value(QString::fromLatin1(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis))
                         .toInt(),
                     0);
        }
    }

    void perScreenColumns_kindGatingCrossScaleFlipAndResetCleanup()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("perscreen-columns")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        FakeScrollingPlacementTarget placementTarget;
        FakeScrollingScreensTarget screensTarget;
        PhosphorPlacementIpc::ScreenInfo scr;
        scr.screen = QStringLiteral("DP-1");
        scr.output = QStringLiteral("DP-1");
        scr.name = QStringLiteral("Display 1");
        screensTarget.screens = {scr};
        FakeScrollingAssignmentsTarget assignmentsTarget;

        FakeScrollingLayoutsTarget layoutsTarget;
        FakeScrollingModesTarget modesTarget;
        PhosphorIpc::IpcRouter router;
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Placement), &placementTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Layouts), &layoutsTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Modes), &modesTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Screens), &screensTarget));
        QVERIFY(router.registerTarget(QString(PhosphorPlacementIpc::Target::Assignments), &assignmentsTarget));
        QTemporaryDir sockDir;
        QVERIFY(sockDir.isValid());
        const QString socketPath = sockDir.filePath(QStringLiteral("p.sock"));
        QVERIFY(router.start(socketPath));
        const auto stopRouter = qScopeGuard([&router] {
            router.stop();
        });

        auto backend = PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);
        QVERIFY(backend != nullptr);

        PhosphorPlacementControlCore::ResolvedPlacementHost resolved;
        resolved.source = PhosphorPlacementControlCore::ResolvedPlacementHost::Source::LegacyHost;
        resolved.configPath = configPath;
        resolved.socketPath = socketPath;

        PhosphorControl::ApplicationController app;
        auto session = PhosphorPlacementControlCore::PlacementControlSession::acquire(&app, resolved, backend.get());
        QVERIFY(session != nullptr);
        PhosphorEngineRuntime::Settings* settings = session->ensureSettings();
        QVERIFY(settings != nullptr);

        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(session->ipcClient()->isConnected(), 3000);

        auto* columns = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-columns")));
        QVERIFY(columns != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(columns->property("screenItems").toList().size() == 1, 3000);

        columns->setProperty("selectedScreen", QStringLiteral("DP-1"));
        QCOMPARE(columns->property("selectedScreen").toString(), QStringLiteral("DP-1"));

        using CD = PhosphorEngineRuntime::ConfigDefaults;
        namespace K = PhosphorEngineRuntime::PerScreenScrollingKey;
        const QString widthKindKey = QString::fromLatin1(K::DefaultColumnWidthKind);
        const QString widthValueKey = QString::fromLatin1(K::DefaultColumnWidthValue);
        const QString widthPresetKey = QString::fromLatin1(K::DefaultColumnWidthPresetIndex);
        const QString displayKey = QString::fromLatin1(K::DefaultColumnDisplay);
        const QString heightKindKey = QString::fromLatin1(K::DefaultWindowHeightKind);
        const QString heightValueKey = QString::fromLatin1(K::DefaultWindowHeightValue);
        const QString heightPresetKey = QString::fromLatin1(K::DefaultWindowHeightPresetIndex);

        // 1. Writing per-screen width value when *Kind is absent also writes *Kind.
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultColumnWidthValue")),
                                          Q_ARG(QVariant, 0.65)));
        QVariantMap map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QVERIFY(map.contains(widthKindKey));
        QCOMPARE(map.value(widthKindKey).toInt(), CD::scrollingDefaultColumnWidthKind());
        QVERIFY(qFuzzyCompare(1.0 + map.value(widthValueKey).toDouble(), 1.65));

        // 2. Writing per-screen width preset index when *Kind is absent also writes *Kind.
        QVERIFY(
            QMetaObject::invokeMethod(columns, "clearScreenSizingOverrides", Q_ARG(QString, QStringLiteral("DP-1"))));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultColumnWidthPresetIndex")),
                                          Q_ARG(QVariant, 2)));
        map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QVERIFY(map.contains(widthKindKey));
        QCOMPARE(map.value(widthPresetKey).toInt(), 2);

        // 3. Writing per-screen height value / preset index when *Kind is absent also writes *Kind.
        QVERIFY(
            QMetaObject::invokeMethod(columns, "clearScreenSizingOverrides", Q_ARG(QString, QStringLiteral("DP-1"))));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultWindowHeightValue")),
                                          Q_ARG(QVariant, 720.0)));
        map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QVERIFY(map.contains(heightKindKey));
        QCOMPARE(map.value(heightKindKey).toInt(), CD::scrollingDefaultWindowHeightKind());
        QVERIFY(qFuzzyCompare(1.0 + map.value(heightValueKey).toDouble(), 721.0));

        QVERIFY(
            QMetaObject::invokeMethod(columns, "clearScreenSizingOverrides", Q_ARG(QString, QStringLiteral("DP-1"))));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultWindowHeightPresetIndex")),
                                          Q_ARG(QVariant, 1)));
        map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QVERIFY(map.contains(heightKindKey));
        QCOMPARE(map.value(heightPresetKey).toInt(), 1);

        // 4. Cross-scale kind flip Proportion -> Fixed seeds fixed pixel default, and Fixed -> Proportion
        //    seeds proportion default.
        QVERIFY(
            QMetaObject::invokeMethod(columns, "clearScreenSizingOverrides", Q_ARG(QString, QStringLiteral("DP-1"))));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultColumnWidthKind")),
                                          Q_ARG(QVariant, CD::scrollingWidthKindFixed())));
        map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QCOMPARE(map.value(widthKindKey).toInt(), CD::scrollingWidthKindFixed());
        QVERIFY(
            qFuzzyCompare(1.0 + map.value(widthValueKey).toDouble(), 1.0 + CD::scrollingDefaultColumnWidthFixedPx()));

        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultColumnWidthKind")),
                                          Q_ARG(QVariant, CD::scrollingWidthKindProportion())));
        map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QCOMPARE(map.value(widthKindKey).toInt(), CD::scrollingWidthKindProportion());
        QVERIFY(qFuzzyCompare(1.0 + map.value(widthValueKey).toDouble(), 1.0 + CD::scrollingDefaultColumnWidthValue()));

        // 5. Resetting *Kind clears dependent *Value and *PresetIndex while preserving unrelated keys.
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultColumnWidthPresetIndex")),
                                          Q_ARG(QVariant, 2)));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultColumnDisplay")), Q_ARG(QVariant, 1)));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultWindowHeightKind")),
                                          Q_ARG(QVariant, CD::scrollingHeightKindFixed())));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultWindowHeightValue")),
                                          Q_ARG(QVariant, 640.0)));
        QVERIFY(QMetaObject::invokeMethod(columns, "setEffectiveValue",
                                          Q_ARG(QString, QStringLiteral("defaultWindowHeightPresetIndex")),
                                          Q_ARG(QVariant, 1)));

        QVERIFY(QMetaObject::invokeMethod(columns, "resetEffectiveAnchor",
                                          Q_ARG(QString, QStringLiteral("defaultColumnWidthKind"))));
        map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QVERIFY(!map.contains(widthKindKey));
        QVERIFY(!map.contains(widthValueKey));
        QVERIFY(!map.contains(widthPresetKey));
        QCOMPARE(map.value(displayKey).toInt(), 1);
        QVERIFY(map.contains(heightKindKey));
        QVERIFY(map.contains(heightValueKey));
        QVERIFY(map.contains(heightPresetKey));

        QVERIFY(QMetaObject::invokeMethod(columns, "resetEffectiveAnchor",
                                          Q_ARG(QString, QStringLiteral("defaultWindowHeightKind"))));
        map = settings->getPerScreenScrollingSettings(QStringLiteral("DP-1"));
        QVERIFY(!map.contains(heightKindKey));
        QVERIFY(!map.contains(heightValueKey));
        QVERIFY(!map.contains(heightPresetKey));
        QCOMPARE(map.value(displayKey).toInt(), 1);

        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
    }

    void scrollingColumnsPage_presetComboPreservesIndexAcrossUnrelatedEdits()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("preset-combo")));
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        auto* columns = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-columns")));
        QVERIFY(columns != nullptr);
        const QUrl columnsUrl =
            app.registry()->entry(QStringLiteral("placement-scrolling:scrolling-columns")).qmlSource;
        QVERIFY(columnsUrl.isValid());

        using CD = PhosphorEngineRuntime::ConfigDefaults;
        columns->values()->setProperty("defaultColumnWidthKind", CD::scrollingWidthKindPreset());
        columns->values()->setProperty("defaultColumnWidthPresetIndex", 2);
        columns->values()->setProperty("defaultWindowHeightKind", CD::scrollingHeightKindPreset());
        columns->values()->setProperty("defaultWindowHeightPresetIndex", 2);

        QQmlEngine engine;
        QQmlComponent component(&engine, columnsUrl);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("controller"), QVariant::fromValue<QObject*>(columns));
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

        auto* widthPresetCombo = pageItem->findChild<QObject*>(QStringLiteral("defaultColumnWidthPresetCombo"));
        auto* heightPresetCombo = pageItem->findChild<QObject*>(QStringLiteral("defaultWindowHeightPresetCombo"));
        QVERIFY(widthPresetCombo != nullptr);
        QVERIFY(heightPresetCombo != nullptr);

        QTRY_COMPARE(widthPresetCombo->property("currentIndex").toInt(), 2);
        QTRY_COMPARE(heightPresetCombo->property("currentIndex").toInt(), 2);

        // An unrelated edit bumps revision and re-evaluates model on both preset ComboBoxes;
        // neither ComboBox may snap back to index 0.
        columns->values()->setProperty("columnWidthStep", 20);
        QTest::qWait(50);

        QCOMPARE(widthPresetCombo->property("currentIndex").toInt(), 2);
        QCOMPARE(heightPresetCombo->property("currentIndex").toInt(), 2);

        window.hide();
        app.discardAll();
    }

    void triggerEditor_applicationWindowOverlayWithoutBindingLoop()
    {
        const QString modulesDir = stagedScrollingOnlyDir();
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-scrolling"), &error), qPrintable(error));

        auto* general = app.registry()->controller(QStringLiteral("placement-scrolling:scrolling-general"));
        QVERIFY(general != nullptr);
        const QUrl generalUrl =
            app.registry()->entry(QStringLiteral("placement-scrolling:scrolling-general")).qmlSource;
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
                        QUrl(QStringLiteral("qrc:/test/ScrollingGeneralWindow.qml")));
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
        QVERIFY2(popups.size() >= 2, "Expected capture popups for wheelFocusTriggers and wheelViewTriggers");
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

QTEST_MAIN(TestPlacementScrollingModule)
#include "test_placement_scrolling_module.moc"
