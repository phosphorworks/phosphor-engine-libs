// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// An engine that floats a window at its open can ask the tracker to move it
// to its free spot or to give it its free size. The frame of a maximized or
// fullscreen window belongs to the compositor, so the tracker declines both
// for such a window. A floating window that the user maximized opened again
// this way on its own workspace, and the free spot moved it off the output
// while the compositor still reported it maximized.

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>

#include <QCoreApplication>
#include <QDir>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

namespace FloatRestoreMaximizedTest {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::WindowTracker;
namespace MetaKey = PhosphorProtocol::Service::WindowMetadataKey;

const QString kScreen = QStringLiteral("Acme:DisplayA:1001");
const QString kAppId = QStringLiteral("org.example.maxfloat");

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }
    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow*,
                                                            const PhosphorLayer::TransportAttachArgs&) override
    {
        return nullptr;
    }
    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback) override
    {
        return 1;
    }
    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

} // namespace FloatRestoreMaximizedTest

using namespace FloatRestoreMaximizedTest;

class TestFloatRestoreMaximized : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_xdgDir;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-float-restore-maximized"));
    }

    void init()
    {
        m_xdgDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_xdgDir->isValid());
        const QString root = m_xdgDir->path();
        for (const char* sub : {"config", "data", "state", "cache"}) {
            QVERIFY(QDir().mkpath(root + QLatin1Char('/') + QLatin1String(sub)));
        }
        qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
        qputenv("XDG_STATE_HOME", (root + QStringLiteral("/state")).toUtf8());
        qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/cache")).toUtf8());
    }

    void cleanup()
    {
        m_xdgDir.reset();
    }

    // A control window gets its free spot and its free size. The same requests
    // for a maximized window reach nothing.
    void restoreSkipsMaximizedWindow()
    {
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        EngineRuntime runtime(std::move(platform));
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        WindowTracker* tracker = runtime.windowTracker();
        tracker->seedScreenDesktop(kScreen, 1);
        PhosphorEngine::PlacementEngineBase* autotile = runtime.autotileEngine();
        QVERIFY(autotile);

        const auto pushWindow = [&](const QString& instanceId, const QRect& frame, bool maximized) {
            QVariantMap extended;
            extended.insert(QString(MetaKey::Width), frame.width());
            extended.insert(QString(MetaKey::Height), frame.height());
            extended.insert(QString(MetaKey::PositionX), frame.x());
            extended.insert(QString(MetaKey::PositionY), frame.y());
            extended.insert(QString(MetaKey::IsMaximized), maximized);
            tracker->setWindowMetadata(instanceId, kAppId, kAppId, instanceId, QString(), 100, 1, QString(),
                                       static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
            const QString windowId = kAppId + QLatin1Char('|') + instanceId;
            tracker->setFrameGeometry(windowId, frame.x(), frame.y(), frame.width(), frame.height());
            return windowId;
        };
        const QString plain = pushWindow(QStringLiteral("mfPlain"), QRect(600, 300, 500, 400), false);
        const QString maxed = pushWindow(QStringLiteral("mfMaxed"), QRect(0, 0, 1920, 1080), true);
        QCoreApplication::processEvents();

        const QRect freeSpot(150, 160, 840, 620);
        const QSize freeSize(700, 500);
        QSignalSpy spy(tracker, &WindowTracker::applyGeometryRequested);

        Q_EMIT autotile->geometryRestoreRequested(plain, freeSpot, kScreen);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), plain);
        QCOMPARE(
            QRect(spy.at(0).at(1).toInt(), spy.at(0).at(2).toInt(), spy.at(0).at(3).toInt(), spy.at(0).at(4).toInt()),
            freeSpot);
        spy.clear();
        Q_EMIT autotile->sizeRestoreRequested(plain, freeSize, kScreen);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(QSize(spy.at(0).at(3).toInt(), spy.at(0).at(4).toInt()), freeSize);
        QVERIFY(spy.at(0).at(7).toBool());
        spy.clear();

        Q_EMIT autotile->geometryRestoreRequested(maxed, freeSpot, kScreen);
        Q_EMIT autotile->sizeRestoreRequested(maxed, freeSize, kScreen);
        QCOMPARE(spy.count(), 0);
    }
};

QTEST_MAIN(TestFloatRestoreMaximized)
#include "test_float_restore_maximized.moc"
