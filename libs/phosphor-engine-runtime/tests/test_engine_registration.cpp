// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineRegistration.h>

#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorSurface/DecorationSurfaceRegistry.h>
#include <PhosphorSurface/SurfacePackLocation.h>
#include <PhosphorZoneRendering/OverlayPackLocation.h>

#include <QTest>

using namespace PhosphorEngineRuntime;

class TestEngineRegistration : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(QString());
        PhosphorZoneRendering::setOverlayPackDataSubdir(QString());
    }

    void aProcessWithoutFoldersGetsTheSharedOnes()
    {
        QTest::failOnWarning();
        registerEngineRuntime();
        QCOMPARE(PhosphorSurfaceShaders::surfacePackDataSubdir(),
                 PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/surface")));
        QCOMPARE(PhosphorZoneRendering::overlayPackDataSubdir(),
                 PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/overlays")));
        QVERIFY(PhosphorSurfaceShaders::decorationSurfaceSupported(QStringLiteral("window.tiled")));
    }

    void aFolderThatTheHostNamedStays()
    {
        PhosphorSurfaceShaders::setSurfacePackDataSubdir(QStringLiteral("host/surface"));
        registerEngineRuntime();
        QCOMPARE(PhosphorSurfaceShaders::surfacePackDataSubdir(), QStringLiteral("host/surface"));
        QCOMPARE(PhosphorZoneRendering::overlayPackDataSubdir(),
                 PhosphorPaths::commonDataSubdir(QStringLiteral("shaders/overlays")));

        PhosphorZoneRendering::setOverlayPackDataSubdir(QStringLiteral("host/overlays"));
        registerEngineRuntime();
        QCOMPARE(PhosphorZoneRendering::overlayPackDataSubdir(), QStringLiteral("host/overlays"));
    }
};

QTEST_MAIN(TestEngineRegistration)
#include "test_engine_registration.moc"
