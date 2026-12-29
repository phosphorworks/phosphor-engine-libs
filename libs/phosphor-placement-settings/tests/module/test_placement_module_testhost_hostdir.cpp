// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Runs PhosphorControl::ModuleTestHost against `placement.so` in a neutral
// process (no TestHost static initializer) with two distinct host descriptors
// (`host-alpha` and `host-beta`) installed in HostDirectory("placement").
// Built twice with P_ACTIVE_HOST_DESKTOP set to DesktopAlpha or DesktopBeta so
// ModuleTestHost validates `placement.so` cleanly for each host descriptor and
// capability set.

#include <PhosphorControl/ModuleTestHost.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorSurface/SurfacePackLocation.h>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#ifndef P_MODULE_PLUGIN
#error "P_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_STAGING_DIR
#error "P_MODULE_STAGING_DIR must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_ACTIVE_HOST_DESKTOP
#error "P_ACTIVE_HOST_DESKTOP must be defined by tests/CMakeLists.txt"
#endif

namespace {

bool writeDescriptor(const QString& dirPath, const QString& id, const QString& name, const QStringList& desktops,
                     const QStringList& capabilities)
{
    if (!QDir().mkpath(dirPath)) {
        return false;
    }
    QJsonObject obj;
    obj.insert(QStringLiteral("Id"), id);
    obj.insert(QStringLiteral("Name"), name);
    obj.insert(QStringLiteral("SocketRole"), QStringLiteral("phosphor-placement"));
    obj.insert(QStringLiteral("Backend"), QStringLiteral("json"));
    obj.insert(QStringLiteral("ConfigPath"), QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/%1/config.json").arg(id));
    obj.insert(QStringLiteral("Desktops"), QJsonArray::fromStringList(desktops));
    obj.insert(QStringLiteral("Capabilities"), QJsonArray::fromStringList(capabilities));

    QFile file(dirPath + QLatin1Char('/') + id + QStringLiteral(".json"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    return file.write(bytes) == bytes.size();
}

} // namespace

class TestPlacementModuleTestHostHostDir : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("neutral-testhost"));
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(
            PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/surface")));
    }

    void moduleTestHost_passesWithHostDirectoryDescriptor()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString cfg = root.filePath(QStringLiteral("config"));
        const QString data = root.filePath(QStringLiteral("data"));
        const QString sysData = root.filePath(QStringLiteral("sysdata"));
        const QString state = root.filePath(QStringLiteral("state"));
        const QString runtime = root.filePath(QStringLiteral("runtime"));
        QVERIFY(QDir().mkpath(cfg));
        QVERIFY(QDir().mkpath(data));
        QVERIFY(QDir().mkpath(sysData));
        QVERIFY(QDir().mkpath(state));
        QVERIFY(QDir().mkpath(runtime));
        QVERIFY(
            QFile::setPermissions(runtime, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));

        const QString hostsDir = sysData + QStringLiteral("/phosphor-works/placement-hosts");
        QVERIFY(writeDescriptor(hostsDir, QStringLiteral("host-alpha"), QStringLiteral("Host Alpha"),
                                {QStringLiteral("DesktopAlpha")},
                                {QStringLiteral("dynamic-workspaces"), QStringLiteral("kwin-effects")}));
        QVERIFY(writeDescriptor(hostsDir, QStringLiteral("host-beta"), QStringLiteral("Host Beta"),
                                {QStringLiteral("DesktopBeta")},
                                {QStringLiteral("compositor-outputs"), QStringLiteral("external-window-decorations")}));

        qputenv("XDG_CONFIG_HOME", cfg.toUtf8());
        qputenv("XDG_DATA_HOME", data.toUtf8());
        qputenv("XDG_DATA_DIRS", sysData.toUtf8());
        qputenv("XDG_STATE_HOME", state.toUtf8());
        qputenv("XDG_RUNTIME_DIR", runtime.toUtf8());
        qputenv("PHOSPHOR_PLACEMENT_SOCKET", (runtime + QStringLiteral("/placement-test.sock")).toUtf8());
        qputenv("XDG_CURRENT_DESKTOP", QByteArray(P_ACTIVE_HOST_DESKTOP));

        QDir().mkpath(QStringLiteral(P_MODULE_STAGING_DIR));
        PhosphorControl::ModuleTestHost host(QStringLiteral(P_MODULE_PLUGIN));
        host.setStagingDirectory(QStringLiteral(P_MODULE_STAGING_DIR));
        const QStringList problems = host.run();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementModuleTestHostHostDir)
#include "test_placement_module_testhost_hostdir.moc"
