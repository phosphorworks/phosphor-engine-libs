// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// End-to-end tests for the standalone `placement-tiling` control module:
//   * Zero-Kirigami and zero-PhosphorMotionAnimation QML contract
//   * Standalone load via ModuleHost (pages, toggle, search, Apply/Discard/Reset,
//     per-screen override round-trip, active-algorithm custom parameters,
//     algorithm CRUD/import/export path rejection, config preservation)
//   * Coexistence with `placement.so` AND `placement-snapping.so` in both load
//     orders plus simultaneous ApplicationControllers
//   * Offscreen software rendering of TilingGeneralPage and TilingAlgorithmsPage
//     in dark and light themes (optional screenshot export via PHASE5B_SHOT_DIR)

#include "helpers/PluralFormsTranslator.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ConfigPageController.h>
#include <PhosphorControl/ModuleHost.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorControl/PageController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorControl/PageToggle.h>
#include <PhosphorControl/SearchEntry.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorRegistry/PluginCatalog.h>
#include <PhosphorScreens/ScreenIdentity.h>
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
#include <qpa/qplatformscreen.h>
#include <qpa/qwindowsysteminterface.h>

#include <memory>
#include <mutex>
#include <unistd.h>

#ifndef P_TILING_MODULE_PLUGIN
#error "P_TILING_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_SNAPPING_MODULE_PLUGIN
#error "P_SNAPPING_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_PLUGIN
#error "P_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_STAGING_DIR
#error "P_MODULE_STAGING_DIR must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_TILING_MODULE_QML_DIR
#error "P_TILING_MODULE_QML_DIR must be defined by tests/CMakeLists.txt"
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

QString stagedTilingOnlyDir()
{
    static QTemporaryDir dir(stagingTemplate(QStringLiteral("tiling-only")));
    static const QString out = [] {
        if (!dir.isValid()) {
            return QString();
        }
        const QString controlDir = dir.filePath(QStringLiteral("control"));
        if (!QDir().mkpath(controlDir)) {
            return QString();
        }
        if (!stagePlugin(QStringLiteral(P_TILING_MODULE_PLUGIN), controlDir + QStringLiteral("/placement-tiling.so"))) {
            return QString();
        }
        return controlDir;
    }();
    return out;
}

QString stagedAllThreeCoexistenceDir()
{
    static QTemporaryDir dir(stagingTemplate(QStringLiteral("tiling-coexist")));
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
        if (!stagePlugin(QStringLiteral(P_TILING_MODULE_PLUGIN), controlDir + QStringLiteral("/placement-tiling.so"))) {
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

class FakeEdidPlatformScreen final : public QPlatformScreen
{
public:
    FakeEdidPlatformScreen(QString connector, QString manufacturer, QString model, QString serial)
        : m_connector(std::move(connector))
        , m_manufacturer(std::move(manufacturer))
        , m_model(std::move(model))
        , m_serial(std::move(serial))
    {
    }

    QRect geometry() const override
    {
        return QRect(0, 0, 1920, 1080);
    }

    int depth() const override
    {
        return 32;
    }

    QImage::Format format() const override
    {
        return QImage::Format_ARGB32_Premultiplied;
    }

    QString name() const override
    {
        return m_connector;
    }

    QString manufacturer() const override
    {
        return m_manufacturer;
    }

    QString model() const override
    {
        return m_model;
    }

    QString serialNumber() const override
    {
        return m_serial;
    }

private:
    QString m_connector;
    QString m_manufacturer;
    QString m_model;
    QString m_serial;
};

} // namespace

class TestPlacementTilingModule : public QObject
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

        // Expose bundled data/algorithms (and data/layouts for coexistence) via
        // XDG_DATA_DIRS so ScriptedAlgorithmLoader finds real bundled Luau algorithms.
        m_xdgDataDir = std::make_unique<QTemporaryDir>(stagingTemplate(QStringLiteral("xdg-tiling-data")));
        QVERIFY(m_xdgDataDir->isValid());
        const QString dataRoot = m_xdgDataDir->path();
        const QString suiteDir = dataRoot + QStringLiteral("/phosphor-works");
        QVERIFY(QDir().mkpath(suiteDir));

        for (const auto& pair : {QPair<QString, QString>{QStringLiteral("algorithms"), QStringLiteral("*.luau")},
                                 QPair<QString, QString>{QStringLiteral("layouts"), QStringLiteral("*.json")}}) {
            const QString srcDir = QStringLiteral(P_ENGINE_DATA_DIR) + QLatin1Char('/') + pair.first;
            const QString dstDir = suiteDir + QLatin1Char('/') + pair.first;
            if (QDir(srcDir).exists()) {
                QVERIFY(QDir().mkpath(dstDir));
                QDirIterator it(srcDir, {pair.second}, QDir::Files);
                while (it.hasNext()) {
                    const QString file = it.next();
                    QVERIFY(QFile::copy(file, dstDir + QLatin1Char('/') + QFileInfo(file).fileName()));
                }
            }
        }

        m_hadXdgDataDirs = qEnvironmentVariableIsSet("XDG_DATA_DIRS");
        m_savedXdgDataDirs = qgetenv("XDG_DATA_DIRS");
        QByteArray updated = dataRoot.toUtf8();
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
        const QString qmlDir = QStringLiteral(P_TILING_MODULE_QML_DIR);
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
        QVERIFY2(fileCount >= 2, "Expected TilingGeneralPage and TilingAlgorithmsPage");
    }

    void standalone_loadsPagesStagingPerScreenCustomParamsAndCrud()
    {
        const QString modulesDir = stagedTilingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("tiling-standalone")));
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

        // Seed config.json with keys for uninstalled modes ("monocle" and "snapping")
        // to prove saving Tiling never deletes or resets keys of other modes.
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
        {
            QFile seed(configPath);
            QVERIFY(seed.open(QIODevice::WriteOnly | QIODevice::Truncate));
            seed.write(R"({
                "Placement": { "EnabledModes": { "monocle": false } },
                "Snapping": { "Gaps": { "AdjacentThreshold": 77 } }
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));

        const auto meta = host.metadata(QStringLiteral("placement-tiling"));
        QVERIFY(meta.has_value());
        QCOMPARE(meta->id, QStringLiteral("placement-tiling"));
        QVERIFY(!meta->version.isEmpty());
        QCOMPARE(meta->version, QStringLiteral(P_PROJECT_VERSION));

        auto* general = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-tiling:tiling-general")));
        auto* algorithms = app.registry()->controller(QStringLiteral("placement-tiling:tiling-algorithms"));
        QVERIFY(general != nullptr);
        QVERIFY(algorithms != nullptr);

        // Verify Enable Tiling sidebar toggle on the tiling drill group.
        PhosphorControl::PageToggle* toggle = app.pageToggle(QStringLiteral("placement-tiling:tiling"));
        QVERIFY(toggle != nullptr);
        QCOMPARE(toggle->accessibleName(), QStringLiteral("Enable Tiling"));

        // Global staged edit -> Discard -> edit -> Apply.
        QVERIFY(!general->isDirty());
        const double origRatio = general->values()->value(QStringLiteral("splitRatio")).toDouble();
        general->values()->setProperty("splitRatio", 0.65);
        general->values()->setProperty("masterCount", 2);
        general->values()->setProperty("maxWindows", 8);
        general->values()->setProperty("singleWindowAspect", 1);
        general->values()->setProperty("splitRatioStep", 0.10);
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());

        bool modifiedRow = false;
        QVERIFY(QMetaObject::invokeMethod(general, "isRowModified", Q_RETURN_ARG(bool, modifiedRow),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(modifiedRow);

        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QVERIFY(
            qFuzzyCompare(1.0 + general->values()->value(QStringLiteral("splitRatio")).toDouble(), 1.0 + origRatio));

        // Per-screen override round-trip (edit -> dirty -> Discard -> re-edit -> Apply -> resetRow -> resetScreen).
        general->setProperty("currentScreen", QStringLiteral("DP-1"));
        QCOMPARE(general->property("currentScreen").toString(), QStringLiteral("DP-1"));
        QVERIFY(!general->property("currentScreenModified").toBool());

        QVERIFY(QMetaObject::invokeMethod(general, "setScopedValue", Q_ARG(QString, QStringLiteral("splitRatio")),
                                          Q_ARG(QVariant, 0.72)));
        QVERIFY(QMetaObject::invokeMethod(general, "setScopedValue", Q_ARG(QString, QStringLiteral("maxWindows")),
                                          Q_ARG(QVariant, 7)));
        QVERIFY(general->property("currentScreenModified").toBool());
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());

        QVariant effRatio;
        QVERIFY(QMetaObject::invokeMethod(general, "effectiveValue", Q_RETURN_ARG(QVariant, effRatio),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(qFuzzyCompare(1.0 + effRatio.toDouble(), 1.0 + 0.72));

        // Discarding reverts per-screen overrides too.
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QVERIFY(!general->property("currentScreenModified").toBool());

        // Re-apply per-screen overrides + global edits and verify persistence.
        QVERIFY(QMetaObject::invokeMethod(general, "setScopedValue", Q_ARG(QString, QStringLiteral("splitRatio")),
                                          Q_ARG(QVariant, 0.68)));
        QVERIFY(QMetaObject::invokeMethod(general, "setScopedValue", Q_ARG(QString, QStringLiteral("maxWindows")),
                                          Q_ARG(QVariant, 6)));
        general->setProperty("currentScreen", QString());
        general->values()->setProperty("splitRatioStep", 0.08);
        QVERIFY(app.isDirty());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        {
            QFile saved(configPath);
            QVERIFY(saved.open(QIODevice::ReadOnly));
            const QJsonObject doc = QJsonDocument::fromJson(saved.readAll()).object();
            QVERIFY(qFuzzyCompare(1.0
                                      + doc.value(QStringLiteral("Tiling"))
                                            .toObject()
                                            .value(QStringLiteral("Algorithm"))
                                            .toObject()
                                            .value(QStringLiteral("SplitRatioStep"))
                                            .toDouble(),
                                  1.0 + 0.08));
            // Uninstalled mode keys stay intact.
            QCOMPARE(doc.value(QStringLiteral("Placement"))
                         .toObject()
                         .value(QStringLiteral("EnabledModes"))
                         .toObject()
                         .value(QStringLiteral("monocle"))
                         .toBool(true),
                     false);
            QCOMPARE(doc.value(QStringLiteral("Snapping"))
                         .toObject()
                         .value(QStringLiteral("Gaps"))
                         .toObject()
                         .value(QStringLiteral("AdjacentThreshold"))
                         .toInt(),
                     77);
        }

        // Single-row reset on DP-1 removes only splitRatio while keeping maxWindows.
        general->setProperty("currentScreen", QStringLiteral("DP-1"));
        QVERIFY(QMetaObject::invokeMethod(general, "resetRow", Q_ARG(QString, QStringLiteral("splitRatio"))));
        bool ratioOverridden = true;
        bool maxWinOverridden = false;
        QVERIFY(QMetaObject::invokeMethod(general, "isRowModified", Q_RETURN_ARG(bool, ratioOverridden),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(QMetaObject::invokeMethod(general, "isRowModified", Q_RETURN_ARG(bool, maxWinOverridden),
                                          Q_ARG(QString, QStringLiteral("maxWindows"))));
        QVERIFY(!ratioOverridden);
        QVERIFY(maxWinOverridden);
        QVERIFY(QMetaObject::invokeMethod(general, "resetScreenOverrides", Q_ARG(QString, QStringLiteral("DP-1"))));
        QVERIFY(!general->property("currentScreenModified").toBool());
        general->setProperty("currentScreen", QString());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        // Active algorithm custom parameters (dwindle: splitScheme enum + mirror bool).
        QVERIFY(
            QMetaObject::invokeMethod(algorithms, "setDefaultAlgorithm", Q_ARG(QString, QStringLiteral("dwindle"))));
        QTRY_COMPARE(general->property("activeAlgorithmId").toString(), QStringLiteral("dwindle"));
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        const QVariantList dwindleParams = general->property("customParams").toList();
        QVERIFY2(dwindleParams.size() >= 2, "Expected dwindle custom parameters");
        for (const QVariant& item : dwindleParams) {
            const QVariantMap map = item.toMap();
            QVERIFY2(!map.contains(QStringLiteral("value")), "customParams descriptors must not embed live values");
            QVERIFY2(!map.contains(QStringLiteral("isModified")),
                     "customParams descriptors must not embed live modified state");
        }

        // Editing custom parameter values must NOT emit customParamsChanged (which would recreate Repeater delegates).
        QSignalSpy customParamsSpy(general, SIGNAL(customParamsChanged()));
        QVERIFY(customParamsSpy.isValid());

        // Toggling mirror false -> true -> false clears dirty state and modified state.
        QVERIFY(QMetaObject::invokeMethod(general, "setCustomParam", Q_ARG(QString, QStringLiteral("mirror")),
                                          Q_ARG(QVariant, true)));
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());
        bool mirrorModified = false;
        QVERIFY(QMetaObject::invokeMethod(general, "isCustomParamModified", Q_RETURN_ARG(bool, mirrorModified),
                                          Q_ARG(QString, QStringLiteral("mirror"))));
        QVERIFY(mirrorModified);

        QVERIFY(QMetaObject::invokeMethod(general, "setCustomParam", Q_ARG(QString, QStringLiteral("mirror")),
                                          Q_ARG(QVariant, false)));
        QVERIFY(!general->isDirty());
        QVERIFY(!app.isDirty());
        QVERIFY(QMetaObject::invokeMethod(general, "isCustomParamModified", Q_RETURN_ARG(bool, mirrorModified),
                                          Q_ARG(QString, QStringLiteral("mirror"))));
        QVERIFY(!mirrorModified);
        QCOMPARE(customParamsSpy.count(), 0);

        QVERIFY(QMetaObject::invokeMethod(general, "setCustomParam", Q_ARG(QString, QStringLiteral("splitScheme")),
                                          Q_ARG(QVariant, QStringLiteral("Longest side"))));
        QVERIFY(QMetaObject::invokeMethod(general, "setCustomParam", Q_ARG(QString, QStringLiteral("mirror")),
                                          Q_ARG(QVariant, true)));
        QCOMPARE(customParamsSpy.count(), 0);
        QVERIFY(general->isDirty());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());
        QCOMPARE(customParamsSpy.count(), 0);

        QVariant mirrorVal;
        QVERIFY(QMetaObject::invokeMethod(general, "customParamValue", Q_RETURN_ARG(QVariant, mirrorVal),
                                          Q_ARG(QString, QStringLiteral("mirror"))));
        QVERIFY(mirrorVal.toBool());
        QVERIFY(QMetaObject::invokeMethod(general, "isCustomParamModified", Q_RETURN_ARG(bool, mirrorModified),
                                          Q_ARG(QString, QStringLiteral("mirror"))));
        QVERIFY(mirrorModified);

        // Reset custom param restores default.
        QVERIFY(QMetaObject::invokeMethod(general, "resetCustomParam", Q_ARG(QString, QStringLiteral("mirror"))));
        QCOMPARE(customParamsSpy.count(), 0);
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        // Reset to defaults keeps tilingEnabled and defaultAlgorithm intact.
        toggle->requestChecked(false);
        QTRY_VERIFY(!toggle->isChecked());
        app.applyAll();
        QTRY_VERIFY(!app.isDirty());

        general->values()->setProperty("splitRatioStep", 0.20);
        general->resetToDefaults();
        QCOMPARE(general->values()->value(QStringLiteral("tilingEnabled")).toBool(), false);
        QCOMPARE(general->values()->value(QStringLiteral("defaultAlgorithm")).toString(), QStringLiteral("dwindle"));
        QVERIFY(qFuzzyCompare(1.0 + general->values()->value(QStringLiteral("splitRatioStep")).toDouble(),
                              1.0 + PhosphorEngineRuntime::ConfigDefaults::autotileSplitRatioStep()));
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());

        // Algorithm CRUD, visibility toggle, and path rejection.
        const QVariantList initialAlgos = algorithms->property("algorithms").toList();
        QVERIFY2(!initialAlgos.isEmpty(), "Expected bundled Luau algorithms to load");

        QString createdId;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "createAlgorithm", Q_RETURN_ARG(QString, createdId),
                                          Q_ARG(QString, QStringLiteral("Studio Deck")),
                                          Q_ARG(QString, QStringLiteral("blank"))));
        QVERIFY(!createdId.isEmpty());

        QString dupId;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "duplicateAlgorithm", Q_RETURN_ARG(QString, dupId),
                                          Q_ARG(QString, createdId)));
        QVERIFY(!dupId.isEmpty());
        QVERIFY(dupId != createdId);

        // Export and re-import round-trip.
        const QString exportPath = root.filePath(QStringLiteral("exported-algo.luau"));
        bool exported = false;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "exportAlgorithm", Q_RETURN_ARG(bool, exported),
                                          Q_ARG(QString, createdId), Q_ARG(QString, exportPath)));
        QVERIFY(exported);
        QVERIFY(QFile::exists(exportPath));

        bool imported = false;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "importAlgorithm", Q_RETURN_ARG(bool, imported),
                                          Q_ARG(QString, exportPath)));
        QVERIFY(imported);

        // Visibility toggle persists through LayoutRegistry.
        QVERIFY(
            QMetaObject::invokeMethod(algorithms, "setAlgorithmHidden", Q_ARG(QString, createdId), Q_ARG(bool, true)));
        const QVariantList afterHide = algorithms->property("algorithms").toList();
        bool sawHidden = false;
        for (const QVariant& item : afterHide) {
            const QVariantMap map = item.toMap();
            if (map.value(QStringLiteral("id")).toString() == createdId) {
                sawHidden = map.value(QStringLiteral("hiddenFromSelector")).toBool();
            }
        }
        QVERIFY(sawHidden);

        // Built-in algorithms cannot be deleted.
        bool deletedBuiltIn = true;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "deleteAlgorithm", Q_RETURN_ARG(bool, deletedBuiltIn),
                                          Q_ARG(QString, QStringLiteral("bsp"))));
        QVERIFY(!deletedBuiltIn);

        // User algorithm can be deleted.
        bool deletedUser = false;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "deleteAlgorithm", Q_RETURN_ARG(bool, deletedUser),
                                          Q_ARG(QString, dupId)));
        QVERIFY(deletedUser);

        // Non-local URLs, non-.luau files, and relative traversal paths are rejected.
        bool badImportUrl = true;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "importAlgorithm", Q_RETURN_ARG(bool, badImportUrl),
                                          Q_ARG(QString, QStringLiteral("https://example.com/algo.luau"))));
        QVERIFY(!badImportUrl);

        bool badExportPath = true;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "exportAlgorithm", Q_RETURN_ARG(bool, badExportPath),
                                          Q_ARG(QString, createdId), Q_ARG(QString, QStringLiteral("../escape.luau"))));
        QVERIFY(!badExportPath);
    }

    void coexistence_loadsWithPlacementAndSnappingInBothOrdersAndSimultaneousApps()
    {
        const QString modulesDir = stagedAllThreeCoexistenceDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("tiling-coexist-run")));
        QVERIFY(root.isValid());
        const QString redirectA = root.filePath(QStringLiteral("config-a"));
        const QString redirectB = root.filePath(QStringLiteral("config-b"));

        // App A: load placement -> placement-snapping -> placement-tiling.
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
        QVERIFY2(hostA.loadModule(QStringLiteral("placement"), &error), qPrintable(error));
        QVERIFY2(hostA.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));
        QVERIFY2(hostA.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));

        auto* tilingGeneralA = qobject_cast<PhosphorControl::ConfigPageController*>(
            appA.registry()->controller(QStringLiteral("placement-tiling:tiling-general")));
        auto* tilingAlgosA = appA.registry()->controller(QStringLiteral("placement-tiling:tiling-algorithms"));
        QVERIFY(tilingGeneralA != nullptr);
        QVERIFY(tilingAlgosA != nullptr);
        QVERIFY(appA.registry()->controller(QStringLiteral("placement-snapping:snapping-general")) != nullptr);

        // Superseded legacy tiling pages were omitted by placement.so.
        const QStringList omitted = hostA.omittedPages(QStringLiteral("placement"));
        QVERIFY(omitted.contains(QStringLiteral("placement:tiling-simple")));
        QVERIFY(omitted.contains(QStringLiteral("placement:tiling-algorithm")));
        QVERIFY(omitted.contains(QStringLiteral("placement:tiling-library")));
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     appA.registry()->controller(QStringLiteral("placement:tiling-simple"))),
                 nullptr);
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     appA.registry()->controller(QStringLiteral("placement:tiling-algorithm"))),
                 nullptr);
        QCOMPARE(qobject_cast<PhosphorControl::ConfigPageController*>(
                     appA.registry()->controller(QStringLiteral("placement:tiling-library"))),
                 nullptr);

        // Transition pages remain reachable until Phase 5d.
        auto* tilingBehaviorA = qobject_cast<PhosphorControl::ConfigPageController*>(
            appA.registry()->controller(QStringLiteral("placement:tiling-behavior")));
        QVERIFY(tilingBehaviorA != nullptr);
        // Independent standalone mode flags: snapping + tiling loaded, scrolling absent.
        QCOMPARE(tilingBehaviorA->property("hasStandaloneSnappingModule").toBool(), true);
        QCOMPARE(tilingBehaviorA->property("hasStandaloneTilingModule").toBool(), true);
        QCOMPARE(tilingBehaviorA->property("hasStandaloneScrollingModule").toBool(), false);
        QVERIFY(appA.registry()->controller(QStringLiteral("placement:priority")) != nullptr);
        QVERIFY(appA.registry()->controller(QStringLiteral("placement:shortcuts")) != nullptr);

        // Only placement-tiling owns the Tiling toggle (no duplicate on placement:tiling).
        PhosphorControl::PageToggle* toggleA = appA.pageToggle(QStringLiteral("placement-tiling:tiling"));
        QVERIFY(toggleA != nullptr);
        QCOMPARE(appA.pageToggle(QStringLiteral("placement:tiling")), nullptr);

        // Standalone Tiling group (Order 60) sorts ahead of legacy transition
        // group (Order 61) inside @category/window-management even when
        // placement.so loaded first.
        {
            const auto children = appA.registry()->childPages(QStringLiteral("@category/window-management"));
            int standaloneIdx = -1;
            int legacyIdx = -1;
            for (int i = 0; i < children.size(); ++i) {
                if (children.at(i).id == QLatin1String("placement-tiling:tiling")) {
                    standaloneIdx = i;
                } else if (children.at(i).id == QLatin1String("placement:tiling")) {
                    legacyIdx = i;
                }
            }
            QVERIFY(standaloneIdx >= 0);
            QVERIFY(legacyIdx >= 0);
            QVERIFY2(standaloneIdx < legacyIdx,
                     qPrintable(QStringLiteral("Expected placement-tiling:tiling (%1) before placement:tiling (%2)")
                                    .arg(standaloneIdx)
                                    .arg(legacyIdx)));
        }

        // Cross-module toggle-off warning and discard when a remaining placement.so tiling page is dirty.
        if (!toggleA->isChecked()) {
            toggleA->requestChecked(true);
            QTRY_VERIFY(toggleA->isChecked());
            appA.applyAll();
            QTRY_VERIFY(!appA.isDirty());
        }
        QString flippedAnchor;
        bool origBool = false;
        for (const QString& anchor : tilingBehaviorA->anchors()) {
            if (anchor == QLatin1String("tilingEnabled")) {
                continue;
            }
            const QVariant val = tilingBehaviorA->values()->value(anchor);
            if (val.typeId() == QMetaType::Bool) {
                flippedAnchor = anchor;
                origBool = val.toBool();
                tilingBehaviorA->values()->setProperty(anchor.toUtf8().constData(), !origBool);
                break;
            }
        }
        QVERIFY(!flippedAnchor.isEmpty());
        QTRY_VERIFY(!toggleA->uncheckConfirmation().isEmpty());

        toggleA->requestChecked(false);
        QTRY_VERIFY(!toggleA->isChecked());
        QCOMPARE(tilingBehaviorA->values()->value(flippedAnchor).toBool(), origBool);
        appA.discardAll();
        QTRY_VERIFY(!appA.isDirty());

        // App B (simultaneous): load placement-tiling BEFORE placement-snapping and placement.
        PhosphorControl::ApplicationController appB;
        PhosphorControl::ModuleHost hostB(&appB);
        hostB.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        hostB.setSentinelPath(root.filePath(QStringLiteral("control-loading-b")));
        hostB.setConfigRedirect(redirectB);
        hostB.setLiveReload(false);
        hostB.setLocale(QLocale::c());
        hostB.setPrimaryModule(QStringLiteral("placement"));
        hostB.start();

        QVERIFY2(hostB.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));
        QVERIFY2(hostB.loadModule(QStringLiteral("placement-snapping"), &error), qPrintable(error));
        QVERIFY2(hostB.loadModule(QStringLiteral("placement"), &error), qPrintable(error));

        auto* tilingGeneralB = qobject_cast<PhosphorControl::ConfigPageController*>(
            appB.registry()->controller(QStringLiteral("placement-tiling:tiling-general")));
        QVERIFY(tilingGeneralB != nullptr);
        QVERIFY(tilingGeneralB != tilingGeneralA);

        tilingGeneralB->values()->setProperty("maxWindows", 10);
        QTRY_VERIFY(appB.isDirty());
        QVERIFY(!appA.isDirty());
        QCOMPARE(tilingGeneralB->values()->value(QStringLiteral("maxWindows")).toInt(), 10);
        QVERIFY(tilingGeneralA->values()->value(QStringLiteral("maxWindows")).toInt() != 10);

        appB.discardAll();
        QTRY_VERIFY(!appB.isDirty());
    }

    void offscreenSoftwareRender_generalAndAlgorithmsLightAndDark()
    {
        const QString modulesDir = stagedTilingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("tiling-render")));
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));

        auto* general = app.registry()->controller(QStringLiteral("placement-tiling:tiling-general"));
        auto* algorithms = app.registry()->controller(QStringLiteral("placement-tiling:tiling-algorithms"));
        QVERIFY(general != nullptr);
        QVERIFY(algorithms != nullptr);

        // Activate Dwindle so the dynamic custom parameters section renders with
        // real enum + bool controls, modify splitRatio so a per-row reset button
        // shows, and add a custom user algorithm so Included + Mine + Default cards appear.
        QVERIFY(
            QMetaObject::invokeMethod(algorithms, "setDefaultAlgorithm", Q_ARG(QString, QStringLiteral("dwindle"))));
        auto* generalConfig = qobject_cast<PhosphorControl::ConfigPageController*>(general);
        QVERIFY(generalConfig != nullptr);
        generalConfig->values()->setProperty("splitRatio", 0.60);
        QVERIFY(QMetaObject::invokeMethod(general, "setCustomParam", Q_ARG(QString, QStringLiteral("mirror")),
                                          Q_ARG(QVariant, true)));

        QString customId;
        QVERIFY(QMetaObject::invokeMethod(algorithms, "createAlgorithm", Q_RETURN_ARG(QString, customId),
                                          Q_ARG(QString, QStringLiteral("My deck")),
                                          Q_ARG(QString, QStringLiteral("blank"))));
        QVERIFY(!customId.isEmpty());

        QTest::failOnWarning(QRegularExpression(QStringLiteral("coerced to void")));
        QQmlEngine engine;
        const QString shotDir = qEnvironmentVariable("PHASE5B_SHOT_DIR");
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
                        objectName: "pageLoader"
                        x: Metrics.space16
                        y: Metrics.space16
                        width: Math.max(0, parent.width - 2 * Metrics.space16)
                        height: Math.max(0, parent.height - 2 * Metrics.space16)
                        Component.onCompleted: {
                            setSource(host.pageSource, {
                                "controller": host.pageController,
                                "settingsApp": host.settingsApp
                            });
                        }
                    }
                }
            )"),
                            QUrl(QStringLiteral("qrc:/test/TilingHostWrapper.qml")));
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
            QTest::qWait(180);

            if (fileName.startsWith(QLatin1String("tiling-algorithms-"))) {
                // Verify horizontal margin symmetry on the first rendered card's LayoutPreview
                // so zone rectangles are centered with no FlowSpring stretch drift.
                auto findFirstPreview = [](auto&& self, QQuickItem* node) -> QQuickItem* {
                    if (node == nullptr) {
                        return nullptr;
                    }
                    if (node->objectName().startsWith(QLatin1String("algorithmCardPreview_"))) {
                        return node;
                    }
                    for (QQuickItem* child : node->childItems()) {
                        if (QQuickItem* found = self(self, child)) {
                            return found;
                        }
                    }
                    return nullptr;
                };
                QQuickItem* firstPreview = findFirstPreview(findFirstPreview, window.contentItem());
                QVERIFY2(firstPreview != nullptr, "Expected at least one algorithmCardPreview_* item");
                QVERIFY(firstPreview->width() > 0.0);
                qreal minLeft = firstPreview->width();
                qreal maxRight = 0.0;
                int zoneCount = 0;
                for (QQuickItem* child : firstPreview->childItems()) {
                    if (child && child->isVisible() && child->width() > 0.0 && child->height() > 0.0) {
                        minLeft = qMin(minLeft, child->x());
                        maxRight = qMax(maxRight, child->x() + child->width());
                        ++zoneCount;
                    }
                }
                QVERIFY2(zoneCount > 0, "Expected visible zone rectangles inside first card LayoutPreview");
                const qreal leftMargin = minLeft;
                const qreal rightMargin = firstPreview->width() - maxRight;
                QVERIFY2(qAbs(leftMargin - rightMargin) <= 3.0,
                         qPrintable(QStringLiteral("Asymmetric LayoutPreview margins on %1: left=%2 right=%3")
                                        .arg(fileName)
                                        .arg(leftMargin)
                                        .arg(rightMargin)));
            }

            const QImage img = window.grabWindow();
            QVERIFY2(!img.isNull(), qPrintable(fileName));
            QCOMPARE(img.width(), 1000);
            QCOMPARE(img.height(), 820);
            QVERIFY2(imageHasVisualVariance(img), qPrintable(QStringLiteral("Rendered blank image: ") + fileName));

            if (!shotDir.isEmpty()) {
                const QString outPath = shotDir + QLatin1Char('/') + fileName;
                QVERIFY2(img.save(outPath), qPrintable(outPath));
            }
            window.hide();
        };

        const QUrl generalUrl = app.registry()->entry(QStringLiteral("placement-tiling:tiling-general")).qmlSource;
        const QUrl algorithmsUrl =
            app.registry()->entry(QStringLiteral("placement-tiling:tiling-algorithms")).qmlSource;
        QVERIFY(generalUrl.isValid());
        QVERIFY(algorithmsUrl.isValid());

        renderPage(generalUrl, general, true, QStringLiteral("tiling-general-dark.png"));
        renderPage(generalUrl, general, false, QStringLiteral("tiling-general-light.png"));
        renderPage(algorithmsUrl, algorithms, true, QStringLiteral("tiling-algorithms-dark.png"));
        renderPage(algorithmsUrl, algorithms, false, QStringLiteral("tiling-algorithms-light.png"));
    }

    /// The count of a card goes to the catalog, so a language with more than
    /// one plural form gets the form of the number. English has its own text
    /// for one.
    void algorithmCards_windowCountUsesThePluralForms()
    {
        const QString modulesDir = stagedTilingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());
        QTemporaryDir root(stagingTemplate(QStringLiteral("tiling-plurals")));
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));
        const QString pageId = QStringLiteral("placement-tiling:tiling-algorithms");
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
            const bool called = QMetaObject::invokeMethod(page.get(), "_windowCountLabel", Q_RETURN_ARG(QString, text),
                                                          Q_ARG(int, count));
            return called ? text : QStringLiteral("not called");
        };
        QCOMPARE(label(0), QStringLiteral("0 windows"));
        QCOMPARE(label(1), QStringLiteral("1 window"));
        QCOMPARE(label(2), QStringLiteral("2 windows"));

        PluralFormsTranslator translator("TilingAlgorithmsPage");
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const auto removeTranslator = qScopeGuard([&translator] {
            QCoreApplication::removeTranslator(&translator);
        });
        QCOMPARE(label(2), QStringLiteral("few: 2 windows"));
        QCOMPARE(label(5), QStringLiteral("many: 5 windows"));
    }

    void newAlgorithmDialog_returnKeyCreatesExactlyOneAlgorithm()
    {
        const QString modulesDir = stagedTilingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("tiling-dialog-return")));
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));

        auto* algorithms = app.registry()->controller(QStringLiteral("placement-tiling:tiling-algorithms"));
        QVERIFY(algorithms != nullptr);
        const QUrl algorithmsUrl =
            app.registry()->entry(QStringLiteral("placement-tiling:tiling-algorithms")).qmlSource;

        QTest::failOnWarning(QRegularExpression(QStringLiteral("coerced to void")));
        QQmlEngine engine;
        QQmlComponent wrapper(&engine);
        wrapper.setData(QByteArrayLiteral(R"(
            import QtQuick
            import QtQuick.Controls as QQC2
            QQC2.ApplicationWindow {
                id: win
                property url pageSource
                property var pageController
                property var settingsApp
                width: 960
                height: 760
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
                        QUrl(QStringLiteral("qrc:/test/TilingDialogWindow.qml")));
        QVERIFY2(wrapper.isReady(), qPrintable(wrapper.errorString()));

        QVariantMap initProps;
        initProps.insert(QStringLiteral("pageSource"), algorithmsUrl);
        initProps.insert(QStringLiteral("pageController"), QVariant::fromValue(algorithms));
        initProps.insert(QStringLiteral("settingsApp"), QVariant::fromValue<QObject*>(&app));

        std::unique_ptr<QObject> winObj(wrapper.createWithInitialProperties(initProps));
        QVERIFY2(winObj != nullptr, qPrintable(wrapper.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(winObj.get());
        QVERIFY(window != nullptr);
        QTest::qWait(80);

        const int beforeCount = algorithms->property("algorithms").toList().size();
        auto* popup = window->findChild<QObject*>(QStringLiteral("newAlgorithmPopup"));
        QVERIFY(popup != nullptr);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());

        auto* field = window->findChild<QQuickItem*>(QStringLiteral("newAlgorithmNameField"));
        QVERIFY(field != nullptr);
        field->setProperty("text", QStringLiteral("Focus Grid"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!popup->property("opened").toBool());
        QCOMPARE(algorithms->property("algorithms").toList().size(), beforeCount + 1);
    }

    void externalReload_preservesPerScreenDirtyStateAndRevertsToExternalBaseline()
    {
        const QString modulesDir = stagedTilingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QTemporaryDir root(stagingTemplate(QStringLiteral("tiling-ext-reload")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        PhosphorControl::ApplicationController app;
        PhosphorControl::ModuleHost host(&app);
        host.setSearchPaths({{modulesDir, PhosphorRegistry::PluginOrigin::Development}});
        host.setSentinelPath(root.filePath(QStringLiteral("control-loading")));
        host.setConfigRedirect(redirect);
        host.setLiveReload(false);
        host.setLocale(QLocale::c());
        host.start();

        QString error;
        QVERIFY2(host.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));

        auto* general = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-tiling:tiling-general")));
        QVERIFY(general != nullptr);

        auto* session = PhosphorPlacementControlCore::PlacementControlSession::forApplication(&app);
        QVERIFY(session != nullptr);
        auto* settings = session->sharedSettings();
        QVERIFY(settings != nullptr);

        // Stage a per-screen override in memory.
        general->setProperty("currentScreen", QStringLiteral("DP-1"));
        QVERIFY(QMetaObject::invokeMethod(general, "setScopedValue", Q_ARG(QString, QStringLiteral("splitRatio")),
                                          Q_ARG(QVariant, 0.72)));
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());

        // External process writes a different per-screen override on the same screen.
        {
            QFile ext(configPath);
            QVERIFY(ext.open(QIODevice::WriteOnly | QIODevice::Truncate));
            ext.write(R"({
                "PerScreen": {
                    "Autotile": {
                        "DP-1": {
                            "AutotileMaxWindows": 9
                        }
                    }
                }
            })");
        }

        // Edit-preserving reload adopts disk's MaxWindows=9 while keeping staged SplitRatio=0.72 dirty.
        settings->reloadPreservingLocalEdits();
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());

        QVariant effRatio;
        QVariant effMax;
        QVERIFY(QMetaObject::invokeMethod(general, "effectiveValue", Q_RETURN_ARG(QVariant, effRatio),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(QMetaObject::invokeMethod(general, "effectiveValue", Q_RETURN_ARG(QVariant, effMax),
                                          Q_ARG(QString, QStringLiteral("maxWindows"))));
        QVERIFY(qFuzzyCompare(1.0 + effRatio.toDouble(), 1.0 + 0.72));
        QCOMPARE(effMax.toInt(), 9);

        // Discard reverts staged SplitRatio while keeping the external MaxWindows=9 baseline.
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QVERIFY(!general->isDirty());

        bool ratioOverridden = true;
        bool maxOverridden = false;
        QVERIFY(QMetaObject::invokeMethod(general, "isRowModified", Q_RETURN_ARG(bool, ratioOverridden),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(QMetaObject::invokeMethod(general, "isRowModified", Q_RETURN_ARG(bool, maxOverridden),
                                          Q_ARG(QString, QStringLiteral("maxWindows"))));
        QVERIFY(!ratioOverridden);
        QVERIFY(maxOverridden);
        QVERIFY(QMetaObject::invokeMethod(general, "effectiveValue", Q_RETURN_ARG(QVariant, effMax),
                                          Q_ARG(QString, QStringLiteral("maxWindows"))));
        QCOMPARE(effMax.toInt(), 9);

        // Stage another edit, reload an external change, then Apply and verify both persist to disk.
        QVERIFY(QMetaObject::invokeMethod(general, "setScopedValue", Q_ARG(QString, QStringLiteral("splitRatio")),
                                          Q_ARG(QVariant, 0.74)));
        QVERIFY(general->isDirty());
        {
            QFile ext(configPath);
            QVERIFY(ext.open(QIODevice::WriteOnly | QIODevice::Truncate));
            ext.write(R"({
                "PerScreen": {
                    "Autotile": {
                        "DP-1": {
                            "AutotileMaxWindows": 9,
                            "AutotileMasterCount": 3
                        }
                    }
                }
            })");
        }
        settings->reloadPreservingLocalEdits();
        QVERIFY(general->isDirty());
        QVERIFY(app.isDirty());

        app.applyAll();
        QTRY_VERIFY(!app.isDirty());
        QVERIFY(!general->isDirty());

        {
            QFile saved(configPath);
            QVERIFY(saved.open(QIODevice::ReadOnly));
            const QJsonObject doc = QJsonDocument::fromJson(saved.readAll()).object();
            const QJsonObject dp1 = doc.value(QStringLiteral("PerScreen"))
                                        .toObject()
                                        .value(QStringLiteral("Autotile"))
                                        .toObject()
                                        .value(QStringLiteral("DP-1"))
                                        .toObject();
            QVERIFY(qFuzzyCompare(1.0 + dp1.value(QStringLiteral("AutotileSplitRatio")).toDouble(), 1.0 + 0.74));
            QCOMPARE(dp1.value(QStringLiteral("AutotileMasterCount")).toInt(), 3);
            QCOMPARE(dp1.value(QStringLiteral("AutotileMaxWindows")).toInt(), 9);
        }
    }

    void connectorVsEdidAlias_discardsCleanly()
    {
        const QString modulesDir = stagedTilingOnlyDir();
        QVERIFY(!modulesDir.isEmpty());

        QPlatformScreen* fakeScreen = new FakeEdidPlatformScreen(QStringLiteral("DP-9"), QStringLiteral("Acme"),
                                                                 QStringLiteral("Panel"), QStringLiteral("99001"));
        QWindowSystemInterface::handleScreenAdded(fakeScreen);
        PhosphorScreens::ScreenIdentity::invalidateComputedIdentifiers();
        const auto removeFakeScreen = qScopeGuard([fakeScreen] {
            QWindowSystemInterface::handleScreenRemoved(fakeScreen);
            PhosphorScreens::ScreenIdentity::invalidateComputedIdentifiers();
        });

        const QString edidId = QStringLiteral("Acme:Panel:99001");
        QCOMPARE(PhosphorEngineRuntime::Settings::canonicalPerScreenKey(QStringLiteral("DP-9")), edidId);

        QTemporaryDir root(stagingTemplate(QStringLiteral("tiling-edid-alias")));
        QVERIFY(root.isValid());
        const QString redirect = root.filePath(QStringLiteral("config"));
        const QString configPath =
            redirect + QFileInfo(PhosphorEngineRuntime::ConfigDefaults::configFilePath()).absoluteFilePath();
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        // Seed connector-keyed baseline on disk; Settings migrates it to EDID on load.
        {
            QFile seed(configPath);
            QVERIFY(seed.open(QIODevice::WriteOnly | QIODevice::Truncate));
            seed.write(R"({
                "PerScreen": {
                    "Autotile": {
                        "DP-9": {
                            "AutotileSplitRatio": 0.55
                        }
                    }
                }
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
        QVERIFY2(host.loadModule(QStringLiteral("placement-tiling"), &error), qPrintable(error));

        auto* general = qobject_cast<PhosphorControl::ConfigPageController*>(
            app.registry()->controller(QStringLiteral("placement-tiling:tiling-general")));
        QVERIFY(general != nullptr);

        // Selecting by connector name canonicalizes to the EDID id and sees the migrated baseline cleanly.
        general->setProperty("currentScreen", QStringLiteral("DP-9"));
        QCOMPARE(general->property("currentScreen").toString(), edidId);
        QVERIFY(!general->isDirty());
        QVariant effRatio;
        QVERIFY(QMetaObject::invokeMethod(general, "effectiveValue", Q_RETURN_ARG(QVariant, effRatio),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(qFuzzyCompare(1.0 + effRatio.toDouble(), 1.0 + 0.55));

        // Edit while addressed by EDID, then discard — must revert cleanly to 0.55.
        QVERIFY(QMetaObject::invokeMethod(general, "setScopedValue", Q_ARG(QString, QStringLiteral("splitRatio")),
                                          Q_ARG(QVariant, 0.78)));
        QVERIFY(general->isDirty());
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QVERIFY(!general->isDirty());
        QVERIFY(QMetaObject::invokeMethod(general, "effectiveValue", Q_RETURN_ARG(QVariant, effRatio),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(qFuzzyCompare(1.0 + effRatio.toDouble(), 1.0 + 0.55));

        // Clearing overrides via the connector alias clears the EDID-keyed entry and discards cleanly back to 0.55.
        QVERIFY(QMetaObject::invokeMethod(general, "resetScreenOverrides", Q_ARG(QString, QStringLiteral("DP-9"))));
        QVERIFY(!general->property("currentScreenModified").toBool());
        QVERIFY(general->isDirty());
        app.discardAll();
        QTRY_VERIFY(!app.isDirty());
        QVERIFY(general->property("currentScreenModified").toBool());
        QVERIFY(QMetaObject::invokeMethod(general, "effectiveValue", Q_RETURN_ARG(QVariant, effRatio),
                                          Q_ARG(QString, QStringLiteral("splitRatio"))));
        QVERIFY(qFuzzyCompare(1.0 + effRatio.toDouble(), 1.0 + 0.55));
    }
};

QTEST_MAIN(TestPlacementTilingModule)
#include "test_placement_tiling_module.moc"
