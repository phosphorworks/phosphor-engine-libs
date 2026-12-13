// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Lookups.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPanelSource.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>

#include <QScopeGuard>
#include <QSignalSpy>
#include <QtTest/QtTest>

namespace {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorScreens::IPanelSource;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;

class FakePhysicalScreenSource final : public IPhysicalScreenSource
{
    Q_OBJECT
public:
    explicit FakePhysicalScreenSource(QVector<PhysicalScreen> initial, QObject* parent = nullptr)
        : IPhysicalScreenSource(parent)
        , m_screens(std::move(initial))
    {
    }

    QVector<PhysicalScreen> screens() const override
    {
        return m_screens;
    }

    PhysicalScreen primaryScreen() const override
    {
        return m_screens.isEmpty() ? PhysicalScreen{} : m_screens.first();
    }

    void addScreen(const PhysicalScreen& screen)
    {
        m_screens.append(screen);
        Q_EMIT screenAdded(screen);
    }

private:
    QVector<PhysicalScreen> m_screens;
};

class FakePanelSource final : public IPanelSource
{
    Q_OBJECT
public:
    explicit FakePanelSource(Offsets offsets, QObject* parent = nullptr)
        : IPanelSource(parent)
        , m_offsets(offsets)
    {
    }

    void start() override
    {
        m_started = true;
        Q_EMIT panelOffsetsChanged(nullptr);
    }

    void stop() override
    {
        m_started = false;
    }

    Offsets currentOffsets(QScreen* /*screen*/) const override
    {
        return m_offsets;
    }

    bool ready() const override
    {
        return m_started;
    }

    void requestRequery(int /*delayMs*/ = 0) override
    {
        Q_EMIT requeryCompleted();
    }

private:
    Offsets m_offsets;
    bool m_started = false;
};

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }

    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow* /*win*/,
                                                            const PhosphorLayer::TransportAttachArgs& /*args*/) override
    {
        return nullptr;
    }

    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback /*cb*/) override
    {
        return 1;
    }

    void removeCompositorLostCallback(CompositorLostCookie /*cookie*/) override
    {
    }
};

} // namespace

class TestCompositorScreens final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-compositor-screens"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void testInjectedPhysicalScreensAndPanelsWithoutGeometrySensors()
    {
        const PhysicalScreen screenA{
            .name = QStringLiteral("DP-1"),
            .identifier = QStringLiteral("Acme:DisplayA:1001"),
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
        const PhysicalScreen screenB{
            .name = QStringLiteral("DP-2"),
            .identifier = QStringLiteral("Acme:DisplayB:2002"),
            .geometry = QRect(2560, 0, 1920, 1080),
            .qscreen = nullptr,
        };

        auto fakeScreens = std::make_unique<FakePhysicalScreenSource>(QVector<PhysicalScreen>{screenA, screenB});
        auto* rawScreens = fakeScreens.get();
        auto fakePanels = std::make_unique<FakePanelSource>(IPanelSource::Offsets{.top = 36, .bottom = 48});

        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.panels = std::move(fakePanels);
        platform.physicalScreens = std::move(fakeScreens);
        platform.useGeometrySensors = false;

        EngineRuntime runtime(std::move(platform));
        QVERIFY(runtime.init());
        runtime.start();
        auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });

        auto* mgr = runtime.screenManager();
        QVERIFY(mgr != nullptr);

        // Tracked screens come exclusively from the injected source, with no
        // layer-shell geometry sensors created, and panel readiness propagates
        // from the injected IPanelSource.
        QCOMPARE(mgr->screens().size(), 2);
        QVERIFY(!mgr->hasLogicalScaleSensor(screenA));
        QVERIFY(!mgr->hasLogicalScaleSensor(screenB));
        QVERIFY(mgr->isPanelGeometryReady());

        const QStringList effectiveIds = mgr->effectiveScreenIds();
        QVERIFY(effectiveIds.contains(screenA.identifier));
        QVERIFY(effectiveIds.contains(screenB.identifier));

        // Full screen geometry comes from the injected PhysicalScreen snapshots.
        QCOMPARE(mgr->screenGeometry(screenA.identifier), QRect(0, 0, 2560, 1440));
        QCOMPARE(mgr->screenGeometry(screenB.identifier), QRect(2560, 0, 1920, 1080));

        // Compositor-reported per-output work areas apply directly by connector
        // name without layer-shell geometry sensors or QScreen pointers.
        const QRect compositorAvailA(0, 36, 2560, 1440 - 36 - 48);
        const QRect compositorAvailB(2560, 28, 1920, 1052);
        mgr->setCompositorAvailableGeometry(screenA.name, compositorAvailA);
        mgr->setCompositorAvailableGeometry(screenB.name, compositorAvailB);
        QCOMPARE(mgr->screenAvailableGeometry(screenA.identifier), compositorAvailA);
        QCOMPARE(mgr->screenAvailableGeometry(screenB.identifier), compositorAvailB);

        // Runtime lookup and utility paths resolve through ScreenManager rather
        // than QGuiApplication::screens() / primaryScreen().
        QCOMPARE(PhosphorEngineRuntime::Utils::primaryScreenId(mgr), screenA.identifier);
        QCOMPARE(PhosphorEngineRuntime::Utils::resolvePhysicalScreenId(mgr, screenB.name), screenB.identifier);
        QCOMPARE(PhosphorEngineRuntime::Lookups::resolveScreenId(mgr, QString()), screenA.identifier);
        QCOMPARE(PhosphorEngineRuntime::Lookups::resolveScreenId(mgr, screenB.name), screenB.identifier);
        QCOMPARE(PhosphorEngineRuntime::Utils::screenAspectRatio(mgr, screenA.identifier), 2560.0 / 1440.0);
        QCOMPARE(PhosphorEngineRuntime::Utils::effectiveScreenIdAt(mgr, QPoint(3000, 500)), screenB.identifier);

        // Hotplugging a third output through the injected source updates the runtime.
        const PhysicalScreen screenC{
            .name = QStringLiteral("HDMI-A-1"),
            .identifier = QStringLiteral("Acme:DisplayC:3003"),
            .geometry = QRect(4480, 0, 1280, 720),
            .qscreen = nullptr,
        };
        rawScreens->addScreen(screenC);
        QCOMPARE(mgr->screens().size(), 3);
        QCOMPARE(mgr->screenGeometry(screenC.identifier), QRect(4480, 0, 1280, 720));
        mgr->setCompositorAvailableGeometry(screenC.name, QRect(4480, 30, 1280, 690));
        QCOMPARE(mgr->screenAvailableGeometry(screenC.identifier), QRect(4480, 30, 1280, 690));
    }
};

QTEST_MAIN(TestCompositorScreens)
#include "test_compositor_screens.moc"
