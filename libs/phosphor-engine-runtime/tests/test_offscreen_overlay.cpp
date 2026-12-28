// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorContext/IContextResolver.h>
#include <PhosphorEngineRuntime/ISurfacePresentationHost.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorLayer/Surface.h>
#include <PhosphorOverlay/ShellState.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QtTest>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <utility>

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
        if (!args.scope.contains(QStringLiteral("keepalive"), Qt::CaseInsensitive)) {
            ++*shellWindowCount;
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

    /// The window that keeps the graphics device.
    QQuickWindow* keepAliveWindow() const
    {
        for (const QPointer<QQuickWindow>& window : createdWindows) {
            if (window && window != shellWindow) {
                return window;
            }
        }
        return nullptr;
    }

    int createWindowCount = 0;
    /// The windows other than the one that keeps the graphics device. A test can keep it longer than the transport.
    std::shared_ptr<int> shellWindowCount = std::make_shared<int>(0);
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

/// Placement is on in each context.
class OpenContexts final : public PhosphorContext::IContextResolver
{
public:
    PhosphorContext::ContextHandle handleFor(const QString& screenId) const override
    {
        return handleForPersisted(screenId, 1, {});
    }
    PhosphorContext::ContextHandle globalHandle() const override
    {
        return {};
    }
    PhosphorContext::ContextHandle handleForMode(const QString& screenId,
                                                 PhosphorZones::AssignmentEntry::Mode mode) const override
    {
        return {.screenId = screenId, .virtualDesktop = 1, .activity = {}, .mode = mode};
    }
    PhosphorContext::ContextHandle handleForPersisted(const QString& screenId, int virtualDesktop,
                                                      const QString& activity) const override
    {
        return {.screenId = screenId, .virtualDesktop = virtualDesktop, .activity = activity};
    }
    int currentVirtualDesktop() const override
    {
        return 1;
    }
    QString currentActivity() const override
    {
        return {};
    }
    PhosphorContext::DisabledReason disabledReason(const PhosphorContext::ContextHandle& /*handle*/) const override
    {
        return PhosphorContext::DisabledReason::NotDisabled;
    }
    bool isLocked(const PhosphorContext::ContextHandle& /*handle*/) const override
    {
        return false;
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

    /// The navigation OSD's copy for focus, move and swap. On a scrolling
    /// strip it names the column and the count, because the zone number is
    /// the visible slot and stays the same while the view follows the window.
    /// On a zone layout it keeps the zone number. In a stacked column the
    /// focus copy names the window as well. Push has no column copy, because
    /// the scroll engine refuses a push.
    void navigationOsdStripCopyNamesTheColumn()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/NavigationOsdContent.qml")));
        std::unique_ptr<QObject> osd(component.create());
        QVERIFY2(osd != nullptr, qPrintable(component.errorString()));
        osd->setProperty("success", true);
        osd->setProperty("action", QStringLiteral("focus"));
        osd->setProperty("reason", QStringLiteral("right"));

        const QVariantMap stripEntry{{QStringLiteral("id"), QStringLiteral("app|e")},
                                     {QStringLiteral("zoneNumber"), 2},
                                     {QStringLiteral("columnNumber"), 5},
                                     {QStringLiteral("columnCount"), 6}};
        osd->setProperty("zones", QVariantList{stripEntry});
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("app|e")});
        const QString strip = osd->property("messageText").toString();
        QVERIFY2(strip.contains(QStringLiteral("Focus on Column 5 of 6")), qPrintable(strip));

        osd->setProperty("action", QStringLiteral("move"));
        const QString moved = osd->property("messageText").toString();
        QVERIFY2(moved.contains(QStringLiteral("Column 5 of 6")), qPrintable(moved));
        const QVariantMap stripSource{{QStringLiteral("id"), QStringLiteral("app|d")},
                                      {QStringLiteral("zoneNumber"), 1},
                                      {QStringLiteral("columnNumber"), 4},
                                      {QStringLiteral("columnCount"), 6}};
        osd->setProperty("zones", QVariantList{stripSource, stripEntry});
        osd->setProperty("sourceZoneId", QStringLiteral("app|d"));
        // The OSD shows the strip after the swap. A swap to the left leaves
        // the moved window in column 4 and the window it traded places with in
        // column 5.
        osd->setProperty("reason", QStringLiteral("left"));
        osd->setProperty("action", QStringLiteral("swap"));
        const QString swapped = osd->property("messageText").toString();
        QVERIFY2(swapped.contains(QStringLiteral("Column 4 ↔ Column 5")), qPrintable(swapped));
        // The source is the second column of a linked group that starts at
        // column 3. The swap moved the whole group, so the copy names it by
        // its first column.
        QVariantMap groupedSource = stripSource;
        groupedSource.insert(QStringLiteral("groupColumnNumber"), 3);
        osd->setProperty("zones", QVariantList{groupedSource, stripEntry});
        const QString groupSwapped = osd->property("messageText").toString();
        QVERIFY2(groupSwapped.contains(QStringLiteral("Column 3 ↔ Column 5")), qPrintable(groupSwapped));
        // Wide columns show one at a time, so the window the source traded
        // places with is out of view and has no entry. The copy names the
        // source column only.
        osd->setProperty("zones", QVariantList{stripSource});
        const QString swappedAlone = osd->property("messageText").toString();
        QVERIFY2(swappedAlone.contains(QStringLiteral("Swapped to Column 4 of 6")), qPrintable(swappedAlone));
        // That copy names the own column of the window, as the move copy
        // does, also when the window is in a linked group.
        osd->setProperty("zones", QVariantList{groupedSource});
        const QString groupAlone = osd->property("messageText").toString();
        QVERIFY2(groupAlone.contains(QStringLiteral("Swapped to Column 4 of 6")), qPrintable(groupAlone));
        // A swap inside a stacked column names no target. The window stays in
        // its column, so the copy names no column.
        osd->setProperty("zones", QVariantList{stripSource});
        osd->setProperty("highlightedZoneIds", QVariantList{});
        const QString stackSwap = osd->property("messageText").toString();
        QVERIFY2(!stackSwap.isEmpty() && !stackSwap.contains(QStringLiteral("Column")), qPrintable(stackSwap));
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("app|e")});
        osd->setProperty("zones", QVariantList{stripSource, stripEntry});
        osd->setProperty("sourceZoneId", QString());
        osd->setProperty("reason", QStringLiteral("right"));
        osd->setProperty("action", QStringLiteral("focus"));

        // Up and down inside a stacked column of three: the column alone
        // reads the same on each step, so the copy names the window too.
        const auto stackTile = [](const QString& id, int place) {
            return QVariantMap{{QStringLiteral("id"), id},
                               {QStringLiteral("zoneNumber"), place},
                               {QStringLiteral("columnNumber"), 3},
                               {QStringLiteral("columnCount"), 5},
                               {QStringLiteral("tileNumber"), place},
                               {QStringLiteral("tileCount"), 3}};
        };
        osd->setProperty("zones",
                         QVariantList{stackTile(QStringLiteral("app|p"), 1), stackTile(QStringLiteral("app|q"), 2),
                                      stackTile(QStringLiteral("app|r"), 3)});
        osd->setProperty("reason", QStringLiteral("down"));
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("app|r")});
        const QString down = osd->property("messageText").toString();
        QVERIFY2(down.contains(QStringLiteral("Focus on Window 3 of 3 in Column 3")), qPrintable(down));
        osd->setProperty("reason", QStringLiteral("up"));
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("app|q")});
        const QString up = osd->property("messageText").toString();
        QVERIFY2(up.contains(QStringLiteral("Focus on Window 2 of 3 in Column 3")), qPrintable(up));
        osd->setProperty("reason", QStringLiteral("right"));

        const QVariantMap zoneEntry{{QStringLiteral("id"), QStringLiteral("{0c9585bc-ecae-4e87-a6b8-9d34e9b791f2}")},
                                    {QStringLiteral("zoneNumber"), 3}};
        osd->setProperty("zones", QVariantList{zoneEntry});
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("{0c9585bc-ecae-4e87-a6b8-9d34e9b791f2}")});
        const QString layout = osd->property("messageText").toString();
        QVERIFY2(layout.contains(QStringLiteral("Focus on Zone 3")), qPrintable(layout));
    }

    /// The service runs an event loop while its windows go, and that loop delivers what is due. Each member must still
    /// be there then, and no source may reach the service any more.
    void anEventAtTheEndOfTheServiceDoesNotReachIt()
    {
        const QString screenId = QStringLiteral("DP-1");
        const QRect area(0, 0, 1280, 720);
        SingleScreenSource screenSource(PhysicalScreen{.name = screenId,
                                                       .identifier = screenId,
                                                       .geometry = area,
                                                       .qscreen = QGuiApplication::primaryScreen()});
        ScreenManager screenManager(
            ScreenManager::Config{.physicalScreenSource = &screenSource, .useGeometrySensors = false});
        screenManager.start();
        screenManager.setCompositorAvailableGeometry(screenId, area);

        QTemporaryDir dir;
        const QString layoutDir = dir.filePath(QStringLiteral("layouts"));
        const QString packDir = dir.filePath(QStringLiteral("packs/plain"));
        QVERIFY(QDir().mkpath(layoutDir) && QDir().mkpath(packDir));
        const auto writeFile = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        PhosphorRules::RuleStore rules(dir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry registry(&rules, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Only"), &registry);
        auto* const zone = new PhosphorZones::Zone(layout);
        zone->setZoneNumber(1);
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        registry.addLayout(layout);
        registry.setActiveLayout(layout);
        QVERIFY(registry.activeLayout());

        // A shader on the zones, so that the frame timer runs.
        QVERIFY(writeFile(packDir + QLatin1String("/metadata.json"),
                          R"({"id": "plain", "name": "Plain", "fragmentShader": "effect.frag"})"));
        QVERIFY(writeFile(packDir + QLatin1String("/effect.frag"), "void main() {}\n"));
        ShaderRegistry shaderRegistry;
        shaderRegistry.addSearchPath(dir.filePath(QStringLiteral("packs")));
        const auto packs = shaderRegistry.availableShaders();
        const auto pack = std::ranges::find(packs, QStringLiteral("Plain"), &ShaderRegistry::ShaderInfo::name);
        QVERIFY(pack != packs.cend());
        Settings settings;
        OverlayShaderTree shaders;
        shaders.setBaseline({pack->id, {}});
        settings.setOverlayShaderTree(shaders);
        const auto resetShaders = qScopeGuard([&settings] {
            settings.setOverlayShaderTree({});
        });

        PhosphorAnimation::PhosphorProfileRegistry profileRegistry;
        OpenContexts contexts;
        auto transport = std::make_unique<OffscreenRenderControlTransport>();
        auto* const rawTransport = transport.get();
        auto overlay = std::make_unique<OverlayService>(&screenManager, &shaderRegistry, &profileRegistry,
                                                        std::move(transport), std::make_unique<NullPresentationHost>());
        overlay->setSettings(&settings);
        overlay->setLayoutManager(&registry);
        overlay->setContextResolver(&contexts);
        // Only the members of the service hold this, so it tells whether they are still there.
        auto token = std::make_shared<int>(0);
        const std::weak_ptr<int> members = token;
        overlay->setLayoutSupportResolver([held = std::move(token)](const QString&) {
            return *held;
        });
        overlay->show();
        QVERIFY(overlay->isVisible());
        const auto timerRuns = [service = static_cast<QObject*>(overlay.get())] {
            return std::ranges::any_of(service->findChildren<QTimer*>(), &QTimer::isActive);
        };
        QVERIFY(timerRuns());

        // The window that keeps the graphics device goes last, in the event loop of ~SurfaceManager.
        QTRY_VERIFY(rawTransport->keepAliveWindow());
        bool lastWindowGone = false;
        bool membersThere = false;
        bool timerRan = true;
        QStringList stillConnected;
        connect(rawTransport->keepAliveWindow(), &QObject::destroyed, this,
                [&, service = static_cast<QObject*>(overlay.get())] {
                    lastWindowGone = true;
                    membersThere = !members.expired();
                    timerRan = timerRuns();
                    for (QObject* const sender : std::initializer_list<QObject*>{
                             &registry, registry.activeLayout(), &settings, &shaderRegistry, &screenManager, qGuiApp}) {
                        if (QObject::disconnect(sender, nullptr, service, nullptr)) {
                            stillConnected.append(QString::fromLatin1(sender->metaObject()->className()));
                        }
                    }
                    // Time for the refresh that the change below asked for. The loop goes on after this.
                    QThread::msleep(40);
                });
        registry.activeLayout()->setShowZoneNumbers(!registry.activeLayout()->showZoneNumbers());
        overlay.reset();
        QVERIFY(lastWindowGone);
        QVERIFY(membersThere);
        QVERIFY(!timerRan);
        QCOMPARE(stillConnected, QStringList());
    }

    void aDeferredCallAtTheEndOfTheServiceDoesNothing_data()
    {
        QTest::addColumn<bool>("pickerOpen");
        QTest::newRow("warm up of the windows") << false;
        QTest::newRow("hide of the layout picker") << true;
    }

    /// The host puts some calls off to a later pass of the event loop. The service can go before that.
    void aDeferredCallAtTheEndOfTheServiceDoesNothing()
    {
        QFETCH(const bool, pickerOpen);
        const QString screenId = QStringLiteral("DP-1");
        SingleScreenSource screenSource(PhysicalScreen{.name = screenId,
                                                       .identifier = screenId,
                                                       .geometry = QRect(0, 0, 1280, 720),
                                                       .qscreen = QGuiApplication::primaryScreen()});
        ScreenManager screenManager(
            ScreenManager::Config{.physicalScreenSource = &screenSource, .useGeometrySensors = false});
        screenManager.start();
        QTemporaryDir dir;
        PhosphorRules::RuleStore rules(dir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry registry(&rules, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(dir.path());
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Only"), &registry);
        auto* const zone = new PhosphorZones::Zone(layout);
        zone->setZoneNumber(1);
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        registry.addLayout(layout);

        ShaderRegistry shaderRegistry;
        PhosphorAnimation::PhosphorProfileRegistry profileRegistry;
        auto transport = std::make_unique<OffscreenRenderControlTransport>();
        const std::shared_ptr<int> shellWindows = transport->shellWindowCount;
        auto overlay = std::make_unique<OverlayService>(&screenManager, &shaderRegistry, &profileRegistry,
                                                        std::move(transport), std::make_unique<NullPresentationHost>());
        overlay->setLayoutManager(&registry);
        if (pickerOpen) {
            overlay->showLayoutPicker(screenId);
            QVERIFY(overlay->isLayoutPickerVisible());
        }
        const int windowsBefore = *shellWindows;
        bool ran = false;
        QTimer::singleShot(0, overlay.get(), [&ran, pickerOpen, service = overlay.get()] {
            ran = true;
            if (pickerOpen) {
                service->hideLayoutPicker();
            } else {
                service->warmUpNotifications();
            }
        });
        overlay.reset();
        QVERIFY(ran);
        QCOMPARE(*shellWindows, windowsBefore);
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
