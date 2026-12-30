// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorEngineRuntime/DmabufThumbnail.h>
#include <PhosphorEngineRuntime/ISurfacePresentationHost.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorEngineRuntime/SnapAssistThumbnailProvider.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorProtocol/ZoneTypes.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorSurfaces/SurfaceManager.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QGuiApplication>
#include <QHash>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRect>
#include <QSGRendererInterface>
#include <QScreen>
#include <QSignalSpy>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <QtTest>

#include <memory>
#include <utility>

using PhosphorEngineRuntime::DmabufThumbnailDesc;
using PhosphorEngineRuntime::DmabufThumbnailResult;
using PhosphorEngineRuntime::IOverlayService;
using PhosphorEngineRuntime::ISurfacePresentationHost;
using PhosphorEngineRuntime::OverlayService;
using PhosphorEngineRuntime::ShaderRegistry;
using PhosphorEngineRuntime::SnapAssistThumbnailProvider;
using PhosphorLayer::Anchors;
using PhosphorLayer::ILayerShellTransport;
using PhosphorLayer::ITransportHandle;
using PhosphorLayer::KeyboardInteractivity;
using PhosphorLayer::Layer;
using PhosphorLayer::TransportAttachArgs;
using PhosphorLayer::WindowCreateArgs;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
using PhosphorScreens::ScreenManager;
using PhosphorSurfaces::SurfaceManager;

namespace {

class SharedDeviceTransportHandle final : public ITransportHandle
{
public:
    explicit SharedDeviceTransportHandle(QQuickWindow* win)
        : m_window(win)
    {
    }

    QQuickWindow* window() const override
    {
        return m_window;
    }

    bool isConfigured() const override
    {
        return true;
    }

    void setMargins(QMargins m) override
    {
        m_margins = m;
    }

    void setLayer(Layer l) override
    {
        m_layer = l;
    }

    void setExclusiveZone(int z) override
    {
        m_exclusiveZone = z;
    }

    void setKeyboardInteractivity(KeyboardInteractivity k) override
    {
        m_keyboard = k;
    }

    void setAnchors(Anchors a) override
    {
        m_anchors = a;
    }

    void setDesiredSize(QSize size) override
    {
        m_desiredSize = size;
    }

    QSize configuredSize() const override
    {
        return m_window ? m_window->size() : QSize();
    }

private:
    QQuickWindow* m_window = nullptr;
    QMargins m_margins;
    Layer m_layer = Layer::Overlay;
    int m_exclusiveZone = 0;
    KeyboardInteractivity m_keyboard = KeyboardInteractivity::None;
    Anchors m_anchors;
    QSize m_desiredSize;
};

class SharedDeviceTransport final : public ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return true;
    }

    bool providesWindows() const override
    {
        return false;
    }

    QQuickWindow* createWindow(const WindowCreateArgs& /*args*/) override
    {
        return nullptr;
    }

    std::unique_ptr<ITransportHandle> attach(QQuickWindow* win, const TransportAttachArgs& args) override
    {
        attachedWindows.append(win);
        if (!shellWindow && !args.scope.contains(QStringLiteral("keepalive"), Qt::CaseInsensitive)) {
            shellWindow = win;
        }
        return std::make_unique<SharedDeviceTransportHandle>(win);
    }

    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback /*cb*/) override
    {
        return ++nextCookie;
    }

    void removeCompositorLostCallback(CompositorLostCookie /*cookie*/) override
    {
    }

    CompositorLostCookie nextCookie = 0;
    QVector<QPointer<QQuickWindow>> attachedWindows;
    QPointer<QQuickWindow> shellWindow;
};

class SingleScreenSource final : public IPhysicalScreenSource
{
    Q_OBJECT

public:
    explicit SingleScreenSource(PhysicalScreen screen, QObject* parent = nullptr)
        : IPhysicalScreenSource(parent)
        , m_screen(std::move(screen))
    {
    }

    QVector<PhysicalScreen> screens() const override
    {
        return {m_screen};
    }

    PhysicalScreen primaryScreen() const override
    {
        return m_screen;
    }

private:
    PhysicalScreen m_screen;
};

class RecordingPresentationHost final : public ISurfacePresentationHost
{
public:
    SurfaceManager* observedManager = nullptr;
    QStringList events;
    QStringList* externalEvents = nullptr;
    QRhi* rhiAtAboutToReset = nullptr;
    quint64 genAtAboutToReset = 0;
    QRhi* rhiAtRecreated = nullptr;
    quint64 genAtRecreated = 0;
    QRhi* rhiAtRecoveryFailed = nullptr;
    QHash<QString, QString> importedUrls;
    int importGeneration = 0;
    bool shareGraphicsDevice = true;
    bool preserveImportedUrlsOnReset = false;
    bool deferReveal = false;
    RevealThumbnail pendingReveal;
    QString pendingRevealUrl;
    int thumbnailImportReadyCalls = 0;
    int importThumbnailCalls = 0;
    mutable int thumbnailUrlForCalls = 0;

    void recordEvent(const QString& event)
    {
        events.append(event);
        if (externalEvents) {
            externalEvents->append(event);
        }
    }

    RenderBackend renderBackend() const override
    {
        RenderBackend backend;
        backend.shareGraphicsDevice = shareGraphicsDevice;
        return backend;
    }

    void configureQmlEngine(QQmlEngine& /*engine*/) override
    {
    }

    bool thumbnailImportReady() override
    {
        ++thumbnailImportReadyCalls;
        return true;
    }

    bool importThumbnail(const QString& compositorHandle, const DmabufThumbnailDesc& /*desc*/,
                         RevealThumbnail reveal) override
    {
        ++importThumbnailCalls;
        const QString url =
            QStringLiteral("image://fake-dmabuf/%1/%2").arg(compositorHandle, QString::number(++importGeneration));
        importedUrls.insert(compositorHandle, url);
        if (deferReveal) {
            pendingReveal = std::move(reveal);
            pendingRevealUrl = url;
        } else if (reveal) {
            reveal(url);
        }
        return true;
    }

    QString thumbnailUrlFor(const QString& compositorHandle) const override
    {
        ++thumbnailUrlForCalls;
        return importedUrls.value(compositorHandle);
    }

    void clearThumbnails() override
    {
        importedUrls.clear();
    }

    void onSharedGraphicsDeviceAboutToReset() override
    {
        recordEvent(QStringLiteral("aboutToReset"));
        if (observedManager) {
            rhiAtAboutToReset = observedManager->sharedRhi();
            genAtAboutToReset = observedManager->sharedGraphicsDeviceGeneration();
        }
        if (!preserveImportedUrlsOnReset) {
            importedUrls.clear();
        }
    }

    void onSharedGraphicsDeviceRecreated() override
    {
        recordEvent(QStringLiteral("recreated"));
        if (observedManager) {
            rhiAtRecreated = observedManager->sharedRhi();
            genAtRecreated = observedManager->sharedGraphicsDeviceGeneration();
        }
    }

    void onSharedGraphicsDeviceRecoveryFailed() override
    {
        recordEvent(QStringLiteral("recoveryFailed"));
        if (observedManager) {
            rhiAtRecoveryFailed = observedManager->sharedRhi();
        }
    }
};

QQuickItem* findSnapAssistSlot(QQuickItem* item)
{
    if (!item) {
        return nullptr;
    }
    if (item->metaObject()->indexOfProperty("thumbnails") >= 0
        && item->metaObject()->indexOfProperty("emptyZones") >= 0) {
        return item;
    }
    const auto children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = findSnapAssistSlot(child)) {
            return found;
        }
    }
    return nullptr;
}

struct ServiceFixture
{
    QString screenId = QStringLiteral("DP-1");
    QRect screenGeom = QRect(0, 0, 1280, 720);
    std::unique_ptr<SingleScreenSource> screenSource;
    std::unique_ptr<ScreenManager> screenManager;
    ShaderRegistry shaderRegistry;
    PhosphorAnimation::PhosphorProfileRegistry profileRegistry;
    SharedDeviceTransport* transport = nullptr;
    RecordingPresentationHost* host = nullptr;
    std::unique_ptr<OverlayService> service;

    bool init(bool shareGraphicsDevice = true)
    {
        QScreen* qscreen = QGuiApplication::primaryScreen();
        if (!qscreen) {
            return false;
        }
        screenSource = std::make_unique<SingleScreenSource>(PhysicalScreen{
            .name = screenId,
            .identifier = screenId,
            .geometry = screenGeom,
            .qscreen = qscreen,
        });
        screenManager = std::make_unique<ScreenManager>(ScreenManager::Config{
            .physicalScreenSource = screenSource.get(),
            .useGeometrySensors = false,
        });
        screenManager->start();

        auto ownedTransport = std::make_unique<SharedDeviceTransport>();
        transport = ownedTransport.get();
        auto ownedHost = std::make_unique<RecordingPresentationHost>();
        ownedHost->shareGraphicsDevice = shareGraphicsDevice;
        host = ownedHost.get();

        service = std::make_unique<OverlayService>(screenManager.get(), &shaderRegistry, &profileRegistry,
                                                   std::move(ownedTransport), std::move(ownedHost));
        host->observedManager = service->surfaceManager();
        return service->surfaceManager() != nullptr;
    }
};

} // namespace

class TestOverlaySharedDevice : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void cleanup()
    {
        for (int i = 0; i < 4; ++i) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        }
    }

    void deviceLossRecoveryForwardsHooksInOrder()
    {
        ServiceFixture f;
        QVERIFY(f.init());

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QTRY_VERIFY(sm->sharedRhi() != nullptr);

        QRhi* const initialRhi = sm->sharedRhi();
        QCOMPARE(sm->sharedGraphicsDeviceGeneration(), 1u);
        QCOMPARE(sm->sharedGraphicsDeviceState(), SurfaceManager::SharedGraphicsDeviceState::Ready);

        sm->notifyGraphicsDeviceLost();
        QTRY_COMPARE(f.host->events.size(), 2);

        QCOMPARE(f.host->events, QStringList({QStringLiteral("aboutToReset"), QStringLiteral("recreated")}));
        QCOMPARE(f.host->rhiAtAboutToReset, initialRhi);
        QCOMPARE(f.host->genAtAboutToReset, 1u);
        QVERIFY(f.host->rhiAtRecreated != nullptr);
        QCOMPARE(f.host->rhiAtRecreated, sm->sharedRhi());
        QCOMPARE(f.host->genAtRecreated, 2u);
        QCOMPARE(sm->sharedGraphicsDeviceState(), SurfaceManager::SharedGraphicsDeviceState::Ready);
    }

    void deviceLossRecoveryFailureForwardsFailedHook()
    {
        ServiceFixture f;
        QVERIFY(f.init());

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QTRY_VERIFY(sm->sharedRhi() != nullptr);
        QCOMPARE(sm->sharedGraphicsDeviceGeneration(), 1u);

        sm->setSharedRhiFactory([]() -> QRhi* {
            return nullptr;
        });

        sm->notifyGraphicsDeviceLost();
        QTRY_COMPARE_WITH_TIMEOUT(f.host->events.size(), 2, 5000);

        QCOMPARE(f.host->events, QStringList({QStringLiteral("aboutToReset"), QStringLiteral("recoveryFailed")}));
        QVERIFY(f.host->rhiAtAboutToReset != nullptr);
        QCOMPARE(f.host->rhiAtRecoveryFailed, nullptr);
        QCOMPARE(sm->sharedRhi(), nullptr);
        QCOMPARE(sm->sharedGraphicsDeviceState(), SurfaceManager::SharedGraphicsDeviceState::Failed);
    }

    void deviceLossInvalidatesPresentationThumbnailsAndPreservesRawThumbnails()
    {
        ServiceFixture f;
        QVERIFY(f.init());

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QTRY_VERIFY(sm->sharedRhi() != nullptr);

        PhosphorProtocol::EmptyZoneEntry emptyZone;
        emptyZone.zoneId = QStringLiteral("{11111111-1111-1111-1111-111111111111}");
        emptyZone.x = 0;
        emptyZone.y = 0;
        emptyZone.width = 640;
        emptyZone.height = 720;

        const QString rawHandle = QStringLiteral("{22222222-2222-2222-2222-222222222222}");
        const QString dmabufHandle = QStringLiteral("{33333333-3333-3333-3333-333333333333}");

        PhosphorProtocol::SnapAssistCandidate rawCandidate;
        rawCandidate.windowId = QStringLiteral("raw-app");
        rawCandidate.compositorHandle = rawHandle;
        rawCandidate.caption = QStringLiteral("Raw Window");

        PhosphorProtocol::SnapAssistCandidate dmabufCandidate;
        dmabufCandidate.windowId = QStringLiteral("gpu-app");
        dmabufCandidate.compositorHandle = dmabufHandle;
        dmabufCandidate.caption = QStringLiteral("GPU Window");

        const PhosphorProtocol::EmptyZoneList emptyZones{emptyZone};
        const PhosphorProtocol::SnapAssistCandidateList candidates{rawCandidate, dmabufCandidate};

        f.service->showSnapAssist(f.screenId, emptyZones, candidates);
        QCoreApplication::processEvents();
        QVERIFY(f.service->isSnapAssistVisible());
        QVERIFY(f.transport->shellWindow != nullptr);

        QQuickItem* slot = findSnapAssistSlot(f.transport->shellWindow->contentItem());
        QVERIFY(slot != nullptr);

        // Deliver one CPU raw-pixel thumbnail and one presentation-backed GPU thumbnail.
        const QByteArray rawPixels(4 * 4 * 4, char(0x7f));
        QVERIFY(f.service->setSnapAssistThumbnail(rawHandle, 4, 4, rawPixels));

        DmabufThumbnailDesc desc;
        desc.width = 64;
        desc.height = 64;
        QCOMPARE(f.service->setWindowThumbnailDmabuf(dmabufHandle, desc), DmabufThumbnailResult::Accepted);

        const QString rawPrefix =
            QStringLiteral("image://%1/").arg(QLatin1String(SnapAssistThumbnailProvider::ProviderId));
        const QVariantMap beforeLoss = slot->property("thumbnails").toMap();
        QVERIFY(beforeLoss.contains(rawHandle));
        QVERIFY(beforeLoss.value(rawHandle).toString().startsWith(rawPrefix));
        QVERIFY(beforeLoss.contains(dmabufHandle));
        QVERIFY(beforeLoss.value(dmabufHandle).toString().startsWith(QStringLiteral("image://fake-dmabuf/")));

        QSignalSpy trimmedSpy(f.service.get(), &IOverlayService::snapAssistThumbnailCacheTrimmed);
        QStringList* events = &f.host->events;
        connect(f.service.get(), &IOverlayService::snapAssistThumbnailCacheTrimmed, this, [events]() {
            events->append(QStringLiteral("trimmed"));
        });

        sm->notifyGraphicsDeviceLost();
        QTRY_COMPARE(f.host->events.size(), 3);

        // Presentation host releases GPU resources first, then OverlayService
        // clears presentation URLs and emits snapAssistThumbnailCacheTrimmed,
        // and finally SurfaceManager recreates the shared QRhi.
        QCOMPARE(f.host->events,
                 QStringList({QStringLiteral("aboutToReset"), QStringLiteral("trimmed"), QStringLiteral("recreated")}));
        QCOMPARE(trimmedSpy.count(), 1);

        const QVariantMap afterLoss = slot->property("thumbnails").toMap();
        QVERIFY(!afterLoss.contains(dmabufHandle));
        QVERIFY(afterLoss.contains(rawHandle));
        QCOMPARE(afterLoss.value(rawHandle), beforeLoss.value(rawHandle));

        // Reopening snap assist after recovery still warms the surviving CPU
        // thumbnail while leaving the invalidated presentation handle empty.
        f.service->hideSnapAssist();
        f.service->showSnapAssist(f.screenId, emptyZones, candidates);
        QCoreApplication::processEvents();

        const QVariantMap afterReopen = slot->property("thumbnails").toMap();
        QVERIFY(!afterReopen.contains(dmabufHandle));
        QVERIFY(afterReopen.contains(rawHandle));
        QCOMPARE(afterReopen.value(rawHandle), beforeLoss.value(rawHandle));
    }

    void deviceLossEmitsThumbnailTrimmedEvenWhenSnapAssistIsHidden()
    {
        ServiceFixture f;
        QVERIFY(f.init());

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QTRY_VERIFY(sm->sharedRhi() != nullptr);
        QVERIFY(!f.service->isSnapAssistVisible());

        const QString dmabufHandle = QStringLiteral("{44444444-4444-4444-4444-444444444444}");
        DmabufThumbnailDesc desc;
        desc.width = 64;
        desc.height = 64;
        QCOMPARE(f.service->setWindowThumbnailDmabuf(dmabufHandle, desc), DmabufThumbnailResult::Accepted);
        QVERIFY(!f.host->thumbnailUrlFor(dmabufHandle).isEmpty());

        QSignalSpy trimmedSpy(f.service.get(), &IOverlayService::snapAssistThumbnailCacheTrimmed);

        sm->notifyGraphicsDeviceLost();
        QTRY_COMPARE(f.host->events.size(), 2);

        QCOMPARE(f.host->events, QStringList({QStringLiteral("aboutToReset"), QStringLiteral("recreated")}));
        QCOMPARE(trimmedSpy.count(), 1);
        QVERIFY(f.host->thumbnailUrlFor(dmabufHandle).isEmpty());
    }

    void deviceLossGatesDmabufImportAndSnapAssistWarmLookup()
    {
        ServiceFixture f;
        QVERIFY(f.init());

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QTRY_VERIFY(sm->sharedRhi() != nullptr);
        QCOMPARE(sm->sharedGraphicsDeviceState(), SurfaceManager::SharedGraphicsDeviceState::Ready);

        PhosphorProtocol::EmptyZoneEntry emptyZone;
        emptyZone.zoneId = QStringLiteral("{55555555-5555-5555-5555-555555555555}");
        emptyZone.x = 0;
        emptyZone.y = 0;
        emptyZone.width = 640;
        emptyZone.height = 720;

        const QString rawHandle = QStringLiteral("{66666666-6666-6666-6666-666666666666}");
        const QString dmabufHandle = QStringLiteral("{77777777-7777-7777-7777-777777777777}");

        PhosphorProtocol::SnapAssistCandidate rawCandidate;
        rawCandidate.windowId = QStringLiteral("raw-app");
        rawCandidate.compositorHandle = rawHandle;
        rawCandidate.caption = QStringLiteral("Raw Window");

        PhosphorProtocol::SnapAssistCandidate dmabufCandidate;
        dmabufCandidate.windowId = QStringLiteral("gpu-app");
        dmabufCandidate.compositorHandle = dmabufHandle;
        dmabufCandidate.caption = QStringLiteral("GPU Window");

        const PhosphorProtocol::EmptyZoneList emptyZones{emptyZone};
        const PhosphorProtocol::SnapAssistCandidateList candidates{rawCandidate, dmabufCandidate};

        const QByteArray rawPixels(4 * 4 * 4, char(0x5a));
        QVERIFY(f.service->setSnapAssistThumbnail(rawHandle, 4, 4, rawPixels));

        DmabufThumbnailDesc desc;
        desc.width = 64;
        desc.height = 64;
        QCOMPARE(f.service->setWindowThumbnailDmabuf(dmabufHandle, desc), DmabufThumbnailResult::Accepted);

        // Keep stale host URLs populated across reset so any unguarded
        // thumbnailUrlFor() lookup would surface visibly in the test.
        f.host->preserveImportedUrlsOnReset = true;
        sm->setSharedRhiFactory([]() -> QRhi* {
            return nullptr;
        });

        sm->notifyGraphicsDeviceLost();
        QCoreApplication::sendPostedEvents(sm, QEvent::MetaCall);

        QCOMPARE(sm->sharedGraphicsDeviceState(), SurfaceManager::SharedGraphicsDeviceState::Recovering);
        QCOMPARE(f.host->events, QStringList({QStringLiteral("aboutToReset")}));

        f.host->thumbnailImportReadyCalls = 0;
        f.host->importThumbnailCalls = 0;
        f.host->thumbnailUrlForCalls = 0;

        QCOMPARE(f.service->setWindowThumbnailDmabuf(dmabufHandle, desc), DmabufThumbnailResult::NotReady);
        QCOMPARE(f.host->thumbnailImportReadyCalls, 0);
        QCOMPARE(f.host->importThumbnailCalls, 0);

        f.service->showSnapAssist(f.screenId, emptyZones, candidates);
        QCOMPARE(f.host->thumbnailUrlForCalls, 0);
        QVERIFY(f.transport->shellWindow != nullptr);
        QQuickItem* slot = findSnapAssistSlot(f.transport->shellWindow->contentItem());
        QVERIFY(slot != nullptr);

        const QString rawPrefix =
            QStringLiteral("image://%1/").arg(QLatin1String(SnapAssistThumbnailProvider::ProviderId));
        const QVariantMap duringRecovery = slot->property("thumbnails").toMap();
        QVERIFY(duringRecovery.contains(rawHandle));
        QVERIFY(duringRecovery.value(rawHandle).toString().startsWith(rawPrefix));
        QVERIFY(!duringRecovery.contains(dmabufHandle));

        QTRY_COMPARE_WITH_TIMEOUT(f.host->events.size(), 2, 5000);
        QCOMPARE(f.host->events, QStringList({QStringLiteral("aboutToReset"), QStringLiteral("recoveryFailed")}));
        QCOMPARE(sm->sharedGraphicsDeviceState(), SurfaceManager::SharedGraphicsDeviceState::Failed);

        f.host->thumbnailImportReadyCalls = 0;
        f.host->importThumbnailCalls = 0;
        f.host->thumbnailUrlForCalls = 0;

        QCOMPARE(f.service->setWindowThumbnailDmabuf(dmabufHandle, desc), DmabufThumbnailResult::Refused);
        QCOMPARE(f.host->thumbnailImportReadyCalls, 0);
        QCOMPARE(f.host->importThumbnailCalls, 0);

        f.service->showSnapAssist(f.screenId, emptyZones, candidates);
        QCOMPARE(f.host->thumbnailUrlForCalls, 0);

        const QVariantMap afterFailure = slot->property("thumbnails").toMap();
        QVERIFY(afterFailure.contains(rawHandle));
        QVERIFY(afterFailure.value(rawHandle).toString().startsWith(rawPrefix));
        QVERIFY(!afterFailure.contains(dmabufHandle));
    }

    void nonSharedHostStaysInactiveAndImportsThumbnails()
    {
        ServiceFixture f;
        QVERIFY(f.init(/*shareGraphicsDevice=*/false));

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QCOMPARE(sm->sharedGraphicsDeviceState(), SurfaceManager::SharedGraphicsDeviceState::Inactive);

        const QString dmabufHandle = QStringLiteral("{88888888-8888-8888-8888-888888888888}");
        DmabufThumbnailDesc desc;
        desc.width = 64;
        desc.height = 64;
        QCOMPARE(f.service->setWindowThumbnailDmabuf(dmabufHandle, desc), DmabufThumbnailResult::Accepted);
        QCOMPARE(f.host->importThumbnailCalls, 1);

        PhosphorProtocol::EmptyZoneEntry emptyZone;
        emptyZone.zoneId = QStringLiteral("{99999999-9999-9999-9999-999999999999}");
        emptyZone.x = 0;
        emptyZone.y = 0;
        emptyZone.width = 640;
        emptyZone.height = 720;

        PhosphorProtocol::SnapAssistCandidate candidate;
        candidate.windowId = QStringLiteral("gpu-app");
        candidate.compositorHandle = dmabufHandle;
        candidate.caption = QStringLiteral("GPU Window");

        f.host->thumbnailUrlForCalls = 0;
        f.service->showSnapAssist(f.screenId, {emptyZone}, {candidate});
        QCOMPARE(f.host->thumbnailUrlForCalls, 1);
    }

    void deferredRevealFromBeforeDeviceLossIsIgnored()
    {
        ServiceFixture f;
        QVERIFY(f.init());

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QTRY_VERIFY(sm->sharedRhi() != nullptr);

        PhosphorProtocol::EmptyZoneEntry emptyZone;
        emptyZone.zoneId = QStringLiteral("{aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa}");
        emptyZone.x = 0;
        emptyZone.y = 0;
        emptyZone.width = 640;
        emptyZone.height = 720;

        const QString targetHandle = QStringLiteral("{bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb}");
        PhosphorProtocol::SnapAssistCandidate candidate;
        candidate.windowId = QStringLiteral("target-app");
        candidate.compositorHandle = targetHandle;
        candidate.caption = QStringLiteral("Target Window");

        f.service->showSnapAssist(f.screenId, {emptyZone}, {candidate});
        QCoreApplication::processEvents();
        QVERIFY(f.service->isSnapAssistVisible());
        QVERIFY(f.transport->shellWindow != nullptr);

        QQuickItem* slot = findSnapAssistSlot(f.transport->shellWindow->contentItem());
        QVERIFY(slot != nullptr);

        const QByteArray rawPixels(4 * 4 * 4, char(0x3c));
        QVERIFY(f.service->setSnapAssistThumbnail(targetHandle, 4, 4, rawPixels));

        const QString rawPrefix =
            QStringLiteral("image://%1/").arg(QLatin1String(SnapAssistThumbnailProvider::ProviderId));
        const QString rawUrl = slot->property("thumbnails").toMap().value(targetHandle).toString();
        QVERIFY(rawUrl.startsWith(rawPrefix));

        // Capture a deferred reveal callback before device loss.
        f.host->deferReveal = true;
        DmabufThumbnailDesc desc;
        desc.width = 64;
        desc.height = 64;
        QCOMPARE(f.service->setWindowThumbnailDmabuf(targetHandle, desc), DmabufThumbnailResult::Accepted);
        QVERIFY(static_cast<bool>(f.host->pendingReveal));
        QCOMPARE(slot->property("thumbnails").toMap().value(targetHandle).toString(), rawUrl);

        auto staleReveal = std::move(f.host->pendingReveal);
        const QString staleUrl = f.host->pendingRevealUrl;

        sm->notifyGraphicsDeviceLost();
        QTRY_COMPARE(f.host->events.size(), 2);
        QCOMPARE(f.host->events, QStringList({QStringLiteral("aboutToReset"), QStringLiteral("recreated")}));
        QCOMPARE(slot->property("thumbnails").toMap().value(targetHandle).toString(), rawUrl);

        // Fire the stale pre-reset reveal and verify the CPU thumbnail survives.
        staleReveal(staleUrl);
        QCOMPARE(slot->property("thumbnails").toMap().value(targetHandle).toString(), rawUrl);

        // Verify a new post-reset reveal updates the thumbnail.
        f.host->deferReveal = false;
        QCOMPARE(f.service->setWindowThumbnailDmabuf(targetHandle, desc), DmabufThumbnailResult::Accepted);
        const QString freshUrl = slot->property("thumbnails").toMap().value(targetHandle).toString();
        QVERIFY(freshUrl.startsWith(QStringLiteral("image://fake-dmabuf/")));
        QVERIFY(freshUrl != staleUrl);
    }

    void destroyingServiceWithQueuedDeviceLossFiresNoHostCallbacks()
    {
        ServiceFixture f;
        QVERIFY(f.init());

        SurfaceManager* sm = f.service->surfaceManager();
        QVERIFY(sm != nullptr);
        QTRY_VERIFY(sm->sharedRhi() != nullptr);

        QStringList observedEvents;
        f.host->externalEvents = &observedEvents;

        sm->notifyGraphicsDeviceLost();
        f.host = nullptr;
        f.transport = nullptr;
        f.service.reset();

        for (int i = 0; i < 4; ++i) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        }

        QVERIFY(observedEvents.isEmpty());
    }
};

int main(int argc, char** argv)
{
    // Shared QRhi recovery requires the basic render loop and the Null RHI
    // backend so tests run deterministically on CPU with no GPU.
    qputenv("QSG_RENDER_LOOP", "basic");
    qputenv("QT_QUICK_BACKEND", "rhi");
    qputenv("QSG_RHI_BACKEND", "null");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Null);
    QGuiApplication app(argc, argv);
    TestOverlaySharedDevice test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_overlay_shared_device.moc"
