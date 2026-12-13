// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorEngineRuntime/ISurfacePresentationHost.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorLayer/Surface.h>
#include <PhosphorOverlay/ShellState.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPointer>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QtTest>

#include <memory>

using namespace PhosphorEngineRuntime;
using namespace PhosphorLayer;
using namespace PhosphorScreens;

namespace {

class OffscreenHandle final : public ITransportHandle
{
public:
    OffscreenHandle(QQuickWindow* win, const TransportAttachArgs& args, KeyboardInteractivity* lastKeyboardOut)
        : m_window(win)
        , m_layer(args.layer)
        , m_anchors(args.anchors)
        , m_margins(args.margins)
        , m_keyboard(args.keyboard)
        , m_lastKeyboardOut(lastKeyboardOut)
    {
        if (m_lastKeyboardOut) {
            *m_lastKeyboardOut = m_keyboard;
        }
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
        if (m_lastKeyboardOut) {
            *m_lastKeyboardOut = k;
        }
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
    Layer m_layer = Layer::Overlay;
    Anchors m_anchors;
    QMargins m_margins;
    int m_exclusiveZone = 0;
    KeyboardInteractivity m_keyboard = KeyboardInteractivity::None;
    QSize m_desiredSize;
    KeyboardInteractivity* m_lastKeyboardOut = nullptr;
};

class OffscreenRenderControlTransport final : public ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return true;
    }

    bool providesWindows() const override
    {
        return true;
    }

    QQuickWindow* createWindow(const WindowCreateArgs& args) override
    {
        ++createWindowCount;
        lastCreateArgs = args;
        auto* rc = new QQuickRenderControl();
        auto* win = new QQuickWindow(rc);
        rc->setParent(win);
        createdWindows.append(win);
        createdRenderControls.append(rc);
        if (!shellWindow && !args.scope.contains(QStringLiteral("keepalive"), Qt::CaseInsensitive)) {
            shellRenderControl = rc;
            shellWindow = win;
        }
        return win;
    }

    std::unique_ptr<ITransportHandle> attach(QQuickWindow* win, const TransportAttachArgs& args) override
    {
        ++attachCount;
        KeyboardInteractivity* track = (win == shellWindow) ? &lastKeyboard : nullptr;
        return std::make_unique<OffscreenHandle>(win, args, track);
    }

    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback /*cb*/) override
    {
        return ++nextCookie;
    }

    void removeCompositorLostCallback(CompositorLostCookie /*cookie*/) override
    {
    }

    int createWindowCount = 0;
    int attachCount = 0;
    CompositorLostCookie nextCookie = 0;
    WindowCreateArgs lastCreateArgs;
    QVector<QPointer<QQuickWindow>> createdWindows;
    QVector<QPointer<QQuickRenderControl>> createdRenderControls;
    QPointer<QQuickRenderControl> shellRenderControl;
    QPointer<QQuickWindow> shellWindow;
    KeyboardInteractivity lastKeyboard = KeyboardInteractivity::None;
};

class NullPresentationHost final : public ISurfacePresentationHost
{
public:
    RenderBackend renderBackend() const override
    {
        return {};
    }

    void configureQmlEngine(QQmlEngine& /*engine*/) override
    {
    }

    bool importThumbnail(const QString& /*compositorHandle*/, const DmabufThumbnailDesc& /*desc*/,
                         RevealThumbnail /*reveal*/) override
    {
        return false;
    }

    QString thumbnailUrlFor(const QString& /*compositorHandle*/) const override
    {
        return {};
    }

    void clearThumbnails() override
    {
    }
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

/// Recursively find the first descendant QQuickItem with a non-empty `query`
/// property (CheatsheetContent root loaded inside cheatsheetSlot's Loader).
QQuickItem* findCheatsheetContent(QQuickItem* item)
{
    if (!item) {
        return nullptr;
    }
    if (item->metaObject()->indexOfProperty("query") >= 0 && item->metaObject()->indexOfProperty("shortcuts") >= 0) {
        return item;
    }
    const auto children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = findCheatsheetContent(child)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

class TestOffscreenOverlay : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-offscreen-overlay"));
    }

    void offscreenPassiveShellAndCheatsheetKeyDelivery()
    {
        QScreen* qscreen = QGuiApplication::primaryScreen();
        QVERIFY(qscreen != nullptr);

        const QString screenId = QStringLiteral("DP-1");
        const QRect screenGeom(0, 0, 1280, 720);
        SingleScreenSource screenSource(PhysicalScreen{
            .name = screenId,
            .identifier = screenId,
            .geometry = screenGeom,
            .qscreen = qscreen,
        });

        ScreenManager screenManager(ScreenManager::Config{
            .physicalScreenSource = &screenSource,
            .useGeometrySensors = false,
        });
        screenManager.start();
        screenManager.setCompositorAvailableGeometry(screenId, screenGeom);

        ShaderRegistry shaderRegistry;
        PhosphorAnimation::PhosphorProfileRegistry profileRegistry;

        auto transport = std::make_unique<OffscreenRenderControlTransport>();
        auto* rawTransport = transport.get();
        auto presentation = std::make_unique<NullPresentationHost>();

        QPointer<QQuickWindow> offscreenWindow;
        QPointer<QQuickRenderControl> renderControl;

        {
            OverlayService overlayService(&screenManager, &shaderRegistry, &profileRegistry, std::move(transport),
                                          std::move(presentation));

            // Warm up creates the Item-rooted PassiveOverlayShell inside the
            // host-supplied QQuickRenderControl window.
            overlayService.warmUpNotifications();
            QCoreApplication::processEvents();

            QVERIFY(rawTransport->createWindowCount >= 1);
            QVERIFY(rawTransport->shellWindow != nullptr);
            QVERIFY(rawTransport->shellRenderControl != nullptr);
            QVERIFY(rawTransport->attachCount >= 1);

            offscreenWindow = rawTransport->shellWindow;
            renderControl = rawTransport->shellRenderControl;

            // Window flags and transparent background are applied in C++.
            QVERIFY(offscreenWindow->flags().testFlag(Qt::FramelessWindowHint));
            QVERIFY(offscreenWindow->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
            QCOMPARE(offscreenWindow->color(), QColor(Qt::transparent));

            // Emitting frameSwapped completes primeSurfaceRenderPipeline and
            // returns the idle shell to Hidden.
            Q_EMIT offscreenWindow->frameSwapped();
            QCoreApplication::processEvents();

            // Build a minimal shortcut catalog and open the cheatsheet on DP-1.
            QVariantMap row;
            row.insert(QStringLiteral("id"), QStringLiteral("cycle_layout"));
            row.insert(QStringLiteral("label"), QStringLiteral("Cycle Zone Layout"));
            row.insert(QStringLiteral("category"), QStringLiteral("Layouts"));
            row.insert(QStringLiteral("categoryOrder"), 1);
            row.insert(QStringLiteral("rowOrder"), 1);
            row.insert(QStringLiteral("triggers"), QStringList{QStringLiteral("Meta+Tab")});
            row.insert(QStringLiteral("assigned"), true);
            row.insert(QStringLiteral("mode"), QStringLiteral("all"));
            row.insert(QStringLiteral("description"), QStringLiteral("Cycle through zone layouts"));

            overlayService.showCheatsheet(screenId, QVariantList{row}, QStringLiteral("snapping"), true, true, true,
                                          false);
            QCoreApplication::processEvents();

            QVERIFY(overlayService.isCheatsheetVisible());
            // ShellHost defers Exclusive keyboard interactivity until the first
            // presented frame after remap (the offscreen host's frameSwapped
            // contract documented on ISurfacePresentationHost).
            Q_EMIT offscreenWindow->frameSwapped();
            QCoreApplication::processEvents();

            // Cheatsheet requests exclusive keyboard interactivity and accepts input.
            QCOMPARE(rawTransport->lastKeyboard, KeyboardInteractivity::Exclusive);
            QVERIFY(!offscreenWindow->flags().testFlag(Qt::WindowTransparentForInput));

            QQuickItem* cheatsheetContent = findCheatsheetContent(offscreenWindow->contentItem());
            QVERIFY2(cheatsheetContent != nullptr, "CheatsheetContent did not load inside offscreen Item shell");

            // Simulate a compositor host delivering key events into the offscreen
            // QQuickWindow after activating it: typing must reach the search field.
            offscreenWindow->requestActivate();
            QCoreApplication::processEvents();

            auto sendChar = [&](int key, const QString& text) {
                QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
                QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, text);
                QCoreApplication::sendEvent(offscreenWindow.data(), &press);
                QCoreApplication::sendEvent(offscreenWindow.data(), &release);
            };
            sendChar(Qt::Key_Z, QStringLiteral("z"));
            sendChar(Qt::Key_O, QStringLiteral("o"));
            sendChar(Qt::Key_N, QStringLiteral("n"));
            sendChar(Qt::Key_E, QStringLiteral("e"));
            QCoreApplication::processEvents();

            QCOMPARE(cheatsheetContent->property("query").toString(), QStringLiteral("zone"));

            // Hiding the cheatsheet releases exclusive keyboard interactivity.
            overlayService.hideCheatsheet();
            QCoreApplication::processEvents();
            QCOMPARE(rawTransport->lastKeyboard, KeyboardInteractivity::None);
        }

        // Clean teardown destroys the host-created window and render control.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(offscreenWindow.isNull());
        QVERIFY(renderControl.isNull());
    }
};

QTEST_MAIN(TestOffscreenOverlay)
#include "test_offscreen_overlay.moc"
