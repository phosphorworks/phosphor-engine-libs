// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Every QML file of org.phosphor.placementsettings compiles from the module:
// each import resolves, each type exists and each property that a file sets
// exists on its type. The files are compiled, not created, so they need no
// context. Phosphor.Components, which a host supplies, comes from the pinned
// phosphor-components archive, built into the test as a static module.

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTest>

#include <algorithm>

namespace {

bool hasModule(const QQmlEngine& engine, const QString& relativeDir)
{
    const QStringList paths = engine.importPathList();
    return std::any_of(paths.cbegin(), paths.cend(), [&](const QString& path) {
        return QFileInfo::exists(path + QLatin1Char('/') + relativeDir + QStringLiteral("/qmldir"));
    });
}

} // namespace

class TestPlacementQmlPagesLoad : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void everyFileCompiles_data()
    {
        QTest::addColumn<QString>("file");
        const QString root = QStringLiteral(P_MODULE_QML_DIR);
        QDirIterator it(root, {QStringLiteral("*.qml")}, QDir::Files, QDirIterator::Subdirectories);
        QStringList files;
        while (it.hasNext()) {
            files << QDir(root).relativeFilePath(it.next());
        }
        files.sort();
        // The module has more than 180 files. A wrong directory must not
        // pass with no rows.
        QVERIFY(files.size() > 180);
        for (const QString& file : std::as_const(files)) {
            QTest::newRow(qPrintable(file)) << file;
        }
    }

    void everyFileCompiles()
    {
        QFETCH(QString, file);
        QQmlEngine engine;
        if (!hasModule(engine, QStringLiteral("org/kde/kirigami"))) {
            if (qEnvironmentVariableIsSet("CI")) {
                QFAIL("Kirigami is not installed");
            }
            QSKIP("Kirigami is not installed");
        }
        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/qt/qml/org/phosphor/placementsettings/qml/") + file),
                                QQmlComponent::PreferSynchronous);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    }
};

QTEST_MAIN(TestPlacementQmlPagesLoad)
#include "test_placement_qml_pages_load.moc"
