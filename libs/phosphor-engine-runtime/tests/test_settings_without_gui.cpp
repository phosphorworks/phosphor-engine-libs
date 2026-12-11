// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Settings in a program that runs a plain QCoreApplication, as a tool that
// only reads the config does. It reads no palette there, so the color
// scheme stays unknown.

#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <PhosphorPaths/SuiteDirectories.h>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTest>

using namespace PhosphorEngineRuntime;

class TestSettingsWithoutGui : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(qobject_cast<QGuiApplication*>(QCoreApplication::instance()) == nullptr);
        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-test"));
    }

    /// The color scheme is unknown, before and after a Settings is built,
    /// and the theme colors use their fallback constants.
    void colorScheme_isUnknownWithoutAGuiApplication()
    {
        QCOMPARE(Settings::systemColorSchemeToken(), QString());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto backend = createConfigBackend(dir.filePath(QStringLiteral("config.json")));
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        QCOMPARE(Settings::systemColorSchemeToken(), QString());
        // A fresh config follows the system palette, which is not there.
        QVERIFY(settings.highlightColorRaw().isEmpty());
        QCOMPARE(settings.highlightColor(), ConfigDefaults::highlightFallbackColor());
    }
};

QTEST_GUILESS_MAIN(TestSettingsWithoutGui)
#include "test_settings_without_gui.moc"
