// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorContext/IContextResolver.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ISurfacePresentationHost.h>
#include <PhosphorEngineRuntime/OverlayInternal.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/ShaderRegistry.h>
#include <PhosphorEngineRuntime/ZoneSelectorLayout.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorLayer/Surface.h>
#include <PhosphorOverlay/ShellState.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QPalette>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlProperty>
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
#include <array>
#include <cmath>
#include <initializer_list>
#include <iterator>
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
    /// What the host answers. A test sets these through a pointer it keeps
    /// before the service takes the host.
    bool ready = true;
    bool takes = false;
    int importCalls = 0;

    RenderBackend renderBackend() const override
    {
        return {};
    }

    void configureQmlEngine(QQmlEngine& /*engine*/) override
    {
    }

    bool thumbnailImportReady() override
    {
        return ready;
    }

    bool importThumbnail(const QString& /*compositorHandle*/, const DmabufThumbnailDesc& /*desc*/,
                         RevealThumbnail /*reveal*/) override
    {
        ++importCalls;
        return takes;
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

/// The slot of the zone overlay in the shell.
QQuickItem* findMainOverlaySlot(QQuickItem* item)
{
    if (item->metaObject()->indexOfProperty("labelsTexture") >= 0
        && item->metaObject()->indexOfProperty("previewZones") >= 0) {
        return item;
    }
    const auto children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = findMainOverlaySlot(child)) {
            return found;
        }
    }
    return nullptr;
}

/// The slot of the zone selector in the shell.
QQuickItem* findZoneSelectorSlot(QQuickItem* item)
{
    if (item->metaObject()->indexOfProperty("selectedStripColumn") >= 0
        && item->metaObject()->indexOfProperty("labelHeight") >= 0) {
        return item;
    }
    const auto children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = findZoneSelectorSlot(child)) {
            return found;
        }
    }
    return nullptr;
}

/// The slot of the displays in the shell.
QQuickItem* findOsdSlot(QQuickItem* item)
{
    if (item->metaObject()->indexOfProperty("sourceZoneId") >= 0 && item->metaObject()->indexOfProperty("mode") >= 0) {
        return item;
    }
    const auto children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = findOsdSlot(child)) {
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

    /// The display of a move or a swap. A scrolling strip gives the number of
    /// the column, because the zone number is the visible slot and stays the
    /// same while the view follows the window. A layout with zones gives the
    /// zone and its picture.
    void navigationOsdNamesTheColumnOrTheZone()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/NavigationOsdContent.qml")));
        std::unique_ptr<QObject> osd(component.create());
        QVERIFY2(osd != nullptr, qPrintable(component.errorString()));
        const auto text = [&osd]() {
            return osd->property("text").toString();
        };
        const auto picked = [&osd]() {
            return osd->property("answer").value<QJSValue>().property(QStringLiteral("picked")).toVariant().toList();
        };
        const auto show = [&osd](bool success, const QString& action, const QString& reason) {
            osd->setProperty("success", success);
            osd->setProperty("action", action);
            osd->setProperty("reason", reason);
        };

        const QVariantMap stripTarget{{QStringLiteral("id"), QStringLiteral("app|e")},
                                      {QStringLiteral("zoneNumber"), 2},
                                      {QStringLiteral("columnNumber"), 5},
                                      {QStringLiteral("columnCount"), 6}};
        QVariantMap stripSource{{QStringLiteral("id"), QStringLiteral("app|d")},
                                {QStringLiteral("zoneNumber"), 1},
                                {QStringLiteral("columnNumber"), 4},
                                {QStringLiteral("columnCount"), 6}};
        osd->setProperty("zones", QVariantList{stripSource, stripTarget});
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("app|e")});
        show(true, QStringLiteral("move"), QStringLiteral("right"));
        QCOMPARE(text(), QStringLiteral("Column 5 of 6"));

        osd->setProperty("sourceZoneId", QStringLiteral("app|d"));
        show(true, QStringLiteral("swap"), QStringLiteral("left"));
        QCOMPARE(text(), QStringLiteral("Columns 4 and 5"));
        // The swap moves the whole linked group of the source.
        stripSource.insert(QStringLiteral("groupColumnNumber"), 3);
        osd->setProperty("zones", QVariantList{stripSource, stripTarget});
        QCOMPARE(text(), QStringLiteral("Columns 3 and 5"));
        // The other window is out of view and has no entry.
        osd->setProperty("zones", QVariantList{stripSource});
        QCOMPARE(text(), QStringLiteral("Column 4 of 6"));
        // A swap inside a stacked column has no target.
        osd->setProperty("highlightedZoneIds", QVariantList{});
        QCOMPARE(text(), QStringLiteral("Swapped"));

        const QVariantMap geometry{{QStringLiteral("x"), 0.0},
                                   {QStringLiteral("y"), 0.0},
                                   {QStringLiteral("width"), 0.5},
                                   {QStringLiteral("height"), 1.0}};
        const QString zoneId = QStringLiteral("{0c9585bc-ecae-4e87-a6b8-9d34e9b791f2}");
        osd->setProperty("zones",
                         QVariantList{QVariantMap{{QStringLiteral("id"), zoneId},
                                                  {QStringLiteral("zoneNumber"), 3},
                                                  {QStringLiteral("name"), QStringLiteral("Bottom Left")},
                                                  {QStringLiteral("relativeGeometry"), geometry}}});
        osd->setProperty("highlightedZoneIds", QVariantList{zoneId});
        show(true, QStringLiteral("move"), QStringLiteral("left"));
        QCOMPARE(text(), QStringLiteral("Zone 3"));
        QCOMPARE(picked(), QVariantList{zoneId});

        // A window that grows fills the zones between the two, and the numbers
        // do not tell which ones: this layout counts clockwise.
        const auto cell = [](int number, qreal x, qreal y) {
            return QVariantMap{{QStringLiteral("id"), QStringLiteral("z%1").arg(number)},
                               {QStringLiteral("zoneNumber"), number},
                               {QStringLiteral("relativeGeometry"),
                                QVariantMap{{QStringLiteral("x"), x},
                                            {QStringLiteral("y"), y},
                                            {QStringLiteral("width"), 0.5},
                                            {QStringLiteral("height"), 0.5}}}};
        };
        osd->setProperty("zones", QVariantList{cell(1, 0, 0), cell(2, 0.5, 0), cell(3, 0.5, 0.5), cell(4, 0, 0.5)});
        osd->setProperty("sourceZoneId", QStringLiteral("z1"));
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("z4")});
        show(true, QStringLiteral("span"), QStringLiteral("grow:down"));
        QCOMPARE(text(), QStringLiteral("Zones 1, 4"));
        QCOMPARE(picked(), (QVariantList{QStringLiteral("z1"), QStringLiteral("z4")}));
        osd->setProperty("highlightedZoneIds", QVariantList{QStringLiteral("z3")});
        QCOMPARE(text(), QStringLiteral("Zones 1 to 4"));

        // A key that did nothing says why, in one sentence.
        show(false, QStringLiteral("move"), QStringLiteral("no_adjacent_zone"));
        QCOMPARE(text(), QStringLiteral("No zone is in that direction."));
    }

    /// The overlays have no color of their own: they follow the palette of the
    /// process, also while they are open. A host changes that palette when its
    /// scheme changes.
    void overlayColorsFollowThePaletteLive()
    {
        QQmlEngine engine;
        auto* theme = engine.singletonInstance<QObject*>("Phosphor.Design", "Theme");
        QVERIFY(theme != nullptr);
        theme->setProperty("scheme", QStringLiteral("system"));
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/MessageOsdContent.qml")));
        std::unique_ptr<QObject> osd(component.create());
        QVERIFY2(osd != nullptr, qPrintable(component.errorString()));
        const auto body = [&osd]() {
            for (auto* item : osd->findChildren<QQuickItem*>()) {
                if (item->metaObject()->indexOfProperty("captureMargin") >= 0) {
                    return item->property("backgroundColor").value<QColor>();
                }
            }
            return QColor();
        };

        const QPalette before = QGuiApplication::palette();
        const auto restore = qScopeGuard([&before]() {
            QGuiApplication::setPalette(before);
        });
        const auto apply = [](const QColor& window, const QColor& ink) {
            QPalette palette;
            palette.setColor(QPalette::Window, window);
            palette.setColor(QPalette::Base, window);
            palette.setColor(QPalette::WindowText, ink);
            palette.setColor(QPalette::Text, ink);
            QGuiApplication::setPalette(palette);
        };
        apply(QColor(24, 26, 31), Qt::white);
        QTRY_VERIFY2(body().lightnessF() < 0.3, qPrintable(body().name()));
        apply(QColor(246, 246, 248), Qt::black);
        QTRY_VERIFY2(body().lightnessF() > 0.7, qPrintable(body().name()));
    }

    /// The zones in a picture of a layout are solid tiles while the colors come
    /// from the palette. The colors of the user are the same in a picture and
    /// on the screen.
    void picturesShowTheZoneColorsOfTheUser()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(
            "import QtQuick\nQtObject { property color highlightColor; property color inactiveColor; "
            "property color borderColor; property real activeOpacity; property real inactiveOpacity }",
            QUrl());
        std::unique_ptr<QObject> slot(component.create());
        QVERIFY2(slot != nullptr, qPrintable(component.errorString()));
        const auto fill = [&slot]() {
            return slot->property("inactiveColor").value<QColor>();
        };

        Settings settings;
        // The settings of the other tests come from the same file.
        const auto forget = qScopeGuard([&settings]() {
            settings.setInactiveColorRaw(QString());
        });
        writeColorSettings(slot.get(), &settings);
        QCOMPARE(fill(), settings.inactiveColor());
        writeColorSettings(slot.get(), &settings, nullptr, ZoneColorUse::Picture);
        QCOMPARE(fill(), QGuiApplication::palette().color(QPalette::Active, QPalette::Button));
        QCOMPARE(slot->property("inactiveOpacity").toReal(), 1.0);

        const QColor mine(0x20, 0x60, 0x40);
        settings.setInactiveColor(mine);
        writeColorSettings(slot.get(), &settings, nullptr, ZoneColorUse::Picture);
        QCOMPARE(fill(), mine);
        QCOMPARE(slot->property("inactiveOpacity").toReal(), 1.0);

        settings.setInactiveColor(QColor());
        PhosphorZones::ContextOverlayOverride rule;
        rule.inactiveColor = mine;
        writeColorSettings(slot.get(), &settings, &rule, ZoneColorUse::Picture);
        QCOMPARE(fill(), mine);
    }

    /// The names on a zone are dark in a light scheme, so the default fill hides
    /// a dark wallpaper there. A value of the user or of a rule stays as it is.
    void aZoneHasAStrongFillInALightScheme()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(
            "import QtQuick\nQtObject { property color highlightColor; property color inactiveColor; "
            "property color borderColor; property real activeOpacity; property real inactiveOpacity }",
            QUrl());
        std::unique_ptr<QObject> slot(component.create());
        QVERIFY2(slot != nullptr, qPrintable(component.errorString()));
        const QPalette before = QGuiApplication::palette();
        const auto restore = qScopeGuard([&before]() {
            QGuiApplication::setPalette(before);
        });
        const auto scheme = [](const QColor& window) {
            QPalette palette;
            palette.setColor(QPalette::Window, window);
            QGuiApplication::setPalette(palette);
        };
        Settings settings;
        // The settings of the other tests come from the same file.
        const auto forget = qScopeGuard([&settings]() {
            settings.setInactiveOpacity(ConfigDefaults::inactiveOpacity());
            settings.setInactiveColorRaw(QString());
        });
        const auto pictureEdge = [&]() {
            writeColorSettings(slot.get(), &settings, nullptr, ZoneColorUse::Picture);
            return slot->property("borderColor").value<QColor>().alphaF();
        };
        const auto opacity = [&](const PhosphorZones::ContextOverlayOverride* rule = nullptr) {
            writeColorSettings(slot.get(), &settings, rule);
            return slot->property("inactiveOpacity").toReal();
        };

        scheme(QColor(0x07, 0x0F, 0x22));
        QCOMPARE(opacity(), ConfigDefaults::inactiveOpacity());
        QVERIFY(std::abs(pictureEdge() - 0.08F) < 0.005F);
        scheme(QColor(0xF8, 0xFA, 0xFC));
        QCOMPARE(opacity(), ConfigDefaults::inactiveOpacityLight());
        QVERIFY(std::abs(pictureEdge() - 0.13F) < 0.005F);

        PhosphorZones::ContextOverlayOverride rule;
        rule.inactiveOpacity = 0.2;
        QCOMPARE(opacity(&rule), 0.2);
        rule.inactiveOpacity.reset();
        rule.inactiveColor = QColor(0x20, 0x60, 0x40);
        QCOMPARE(opacity(&rule), ConfigDefaults::inactiveOpacity());

        settings.setInactiveOpacity(0.3);
        QCOMPARE(opacity(), 0.3);
        settings.setInactiveOpacity(ConfigDefaults::inactiveOpacity());
        settings.setInactiveColor(QColor(0x20, 0x60, 0x40));
        QCOMPARE(opacity(), ConfigDefaults::inactiveOpacity());
    }

    /// The shortcut list has the actions that have a key, for the mode of the
    /// screen. A search finds the actions of the other modes that are on.
    void cheatsheetListsTheActionsThatHaveAKey()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/CheatsheetContent.qml")));
        std::unique_ptr<QObject> sheet(component.create());
        QVERIFY2(sheet != nullptr, qPrintable(component.errorString()));
        sheet->setProperty("width", 1280);
        sheet->setProperty("height", 720);
        const auto row = [](const QString& label, const QString& mode, const QStringList& triggers) {
            return QVariantMap{
                {QStringLiteral("id"), label},          {QStringLiteral("label"), label},
                {QStringLiteral("category"), mode},     {QStringLiteral("categoryOrder"), int(mode.size())},
                {QStringLiteral("triggers"), triggers}, {QStringLiteral("assigned"), !triggers.isEmpty()},
                {QStringLiteral("mode"), mode}};
        };
        sheet->setProperty(
            "shortcuts",
            QVariantList{
                row(QStringLiteral("Snap left"), QStringLiteral("snapping"), {QStringLiteral("Meta+Left")}),
                row(QStringLiteral("Snap right"), QStringLiteral("snapping"), {}),
                row(QStringLiteral("Focus column"), QStringLiteral("scrolling"), {QStringLiteral("Meta+Right")})});
        const auto labels = [&sheet]() {
            QStringList out;
            const QVariantList groups = sheet->property("groups").value<QJSValue>().toVariant().toList();
            for (const QVariant& group : groups) {
                const QVariantList rows = group.toMap().value(QStringLiteral("rows")).toList();
                for (const QVariant& entry : rows) {
                    out.append(entry.toMap().value(QStringLiteral("label")).toString());
                }
            }
            return out;
        };
        QCOMPARE(labels(), QStringList{QStringLiteral("Snap left")});
        sheet->setProperty("query", QStringLiteral("column"));
        QCOMPARE(labels(), QStringList{QStringLiteral("Focus column")});
        sheet->setProperty("scrollingAvailable", false);
        QCOMPARE(labels(), QStringList{});
        sheet->setProperty("query", QString());
        QCOMPARE(labels(), QStringList{QStringLiteral("Snap left")});
        // The user turned the mode of the screen off while the sheet is open.
        sheet->setProperty("snappingAvailable", false);
        QCOMPARE(labels(), QStringList{});
    }

    /// The answer to a dma-buf thumbnail. A host that does not know yet
    /// whether it can import answers NotReady and imports nothing, so the
    /// producer does not count the refusal. Only a host that knows answers
    /// Accepted or Refused.
    void dmabufThumbnailAnswerTellsNotReadyApart()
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
        ShaderRegistry shaderRegistry;
        PhosphorAnimation::PhosphorProfileRegistry profileRegistry;
        auto presentation = std::make_unique<NullPresentationHost>();
        NullPresentationHost* host = presentation.get();
        OverlayService overlayService(&screenManager, &shaderRegistry, &profileRegistry,
                                      std::make_unique<OffscreenRenderControlTransport>(), std::move(presentation));

        DmabufThumbnailDesc desc;
        desc.width = 64;
        desc.height = 64;
        const QString handle = QStringLiteral("{11111111-1111-1111-1111-111111111111}");

        host->ready = false;
        host->takes = true;
        QCOMPARE(overlayService.setWindowThumbnailDmabuf(handle, desc), DmabufThumbnailResult::NotReady);
        QCOMPARE(host->importCalls, 0);

        host->ready = true;
        QCOMPARE(overlayService.setWindowThumbnailDmabuf(handle, desc), DmabufThumbnailResult::Accepted);
        QCOMPARE(host->importCalls, 1);

        host->takes = false;
        QCOMPARE(overlayService.setWindowThumbnailDmabuf(handle, desc), DmabufThumbnailResult::Refused);
        QCOMPARE(host->importCalls, 2);
    }

    /// A host can stop the animations for now. The setting stays, and its next change wins again.
    void theHostStopsTheAnimationsForNow()
    {
        SingleScreenSource screenSource(PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = QStringLiteral("DP-1"),
            .geometry = QRect(0, 0, 1280, 720),
            .qscreen = QGuiApplication::primaryScreen(),
        });
        ScreenManager screenManager(ScreenManager::Config{
            .physicalScreenSource = &screenSource,
            .useGeometrySensors = false,
        });
        screenManager.start();
        ShaderRegistry shaderRegistry;
        PhosphorAnimation::PhosphorProfileRegistry profileRegistry;
        OverlayService overlayService(&screenManager, &shaderRegistry, &profileRegistry,
                                      std::make_unique<OffscreenRenderControlTransport>(),
                                      std::make_unique<NullPresentationHost>());
        Settings settings;
        settings.setAnimationsEnabled(true);
        overlayService.setSettings(&settings);
        QVERIFY(overlayService.animationsEnabled());

        overlayService.setAnimationsEnabled(false);
        QVERIFY(!overlayService.animationsEnabled());
        QVERIFY(settings.animationsEnabled());

        settings.setAnimationsEnabled(false);
        overlayService.setAnimationsEnabled(true);
        QVERIFY(overlayService.animationsEnabled());
        settings.setAnimationsEnabled(true);
        settings.setAnimationsEnabled(false);
        QVERIFY(!overlayService.animationsEnabled());
        overlayService.setSettings(nullptr);
    }

    /// A layout for the class of this screen fills its card, also on a screen
    /// that has not the exact shape of the class. A layout for another class
    /// keeps its own shape.
    void layoutCardKeepsOnlyTheShapeOfAnotherScreen_data()
    {
        QTest::addColumn<qreal>("ratio");
        QTest::addColumn<QString>("layoutClass");
        QTest::addColumn<bool>("recommended");
        QTest::addColumn<bool>("fills");
        QTest::newRow("standard on 16:10") << 1.6 << QStringLiteral("standard") << true << true;
        QTest::newRow("ultrawide on 3440x1440") << 3440.0 / 1440.0 << QStringLiteral("ultrawide") << true << true;
        QTest::newRow("any on 16:10") << 1.6 << QStringLiteral("any") << true << true;
        QTest::newRow("ultrawide on 16:10") << 1.6 << QStringLiteral("ultrawide") << false << false;
    }

    void layoutCardKeepsOnlyTheShapeOfAnotherScreen()
    {
        QFETCH(qreal, ratio);
        QFETCH(QString, layoutClass);
        QFETCH(bool, recommended);
        QFETCH(bool, fills);
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/OverlayLayoutCard.qml")));
        const QVariantMap layout{{QStringLiteral("id"), QStringLiteral("l")},
                                 {QStringLiteral("displayName"), QStringLiteral("L")},
                                 {QStringLiteral("zones"), QVariantList{}},
                                 {QStringLiteral("aspectRatioClass"), layoutClass},
                                 {QStringLiteral("recommended"), recommended}};
        const std::unique_ptr<QObject> object(
            component.createWithInitialProperties({{QStringLiteral("layout"), layout},
                                                   {QStringLiteral("previewWidth"), 160},
                                                   {QStringLiteral("ratio"), ratio}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        QQuickItem* picture = nullptr;
        const auto parts = object->findChildren<QQuickItem*>();
        for (QQuickItem* part : parts) {
            if (part->property("ownShape").isValid()) {
                picture = part;
            }
        }
        QVERIFY(picture != nullptr);
        const QQuickItem* const well = picture->parentItem();
        const qreal margin = well->width() - picture->width();
        QVERIFY(margin > 0);
        QCOMPARE(qFuzzyCompare(picture->height(), well->height() - margin), fills);
    }

    /// The picker names the shape of a layout for another shape of screen in
    /// a chip after the name, as the design does. The other cards have none.
    void pickerNamesTheShapeOfAnotherScreen()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/LayoutPickerContent.qml")));
        const auto layout = [](const QString& id, const QString& layoutClass, bool recommended) {
            return QVariantMap{{QStringLiteral("id"), id},
                               {QStringLiteral("displayName"), id},
                               {QStringLiteral("zones"), QVariantList{}},
                               {QStringLiteral("aspectRatioClass"), layoutClass},
                               {QStringLiteral("recommended"), recommended}};
        };
        const QVariantList layouts{layout(QStringLiteral("Grid"), QStringLiteral("any"), true),
                                   layout(QStringLiteral("Focus"), QStringLiteral("standard"), true),
                                   layout(QStringLiteral("Wide"), QStringLiteral("ultrawide"), false),
                                   layout(QStringLiteral("Panorama"), QStringLiteral("super-ultrawide"), false),
                                   layout(QStringLiteral("Tall"), QStringLiteral("portrait"), false)};
        QQuickItem parent;
        const std::unique_ptr<QObject> object(component.createWithInitialProperties(
            {{QStringLiteral("parent"), QVariant::fromValue(&parent)}, {QStringLiteral("layouts"), layouts}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        QStringList chips;
        QStringList names;
        QList<QQuickItem*> open{qobject_cast<QQuickItem*>(object.get())};
        while (!open.isEmpty()) {
            QQuickItem* const item = open.takeFirst();
            open += item->childItems();
            if (item->property("shapeName").isValid()) {
                chips.append(item->property("text").toString() + u'|' + item->property("chip").toString());
                names.append(QQmlProperty(item, QStringLiteral("Accessible.name"), qmlContext(item)).read().toString());
            }
        }
        chips.sort();
        names.sort();
        QCOMPARE(chips,
                 (QStringList{QStringLiteral("Focus|"), QStringLiteral("Grid|"), QStringLiteral("Panorama|32:9"),
                              QStringLiteral("Tall|9:16"), QStringLiteral("Wide|21:9")}));
        // A screen reader says the shape with the name.
        QCOMPARE(names,
                 (QStringList{QStringLiteral("Focus"), QStringLiteral("Grid"), QStringLiteral("Panorama, 32:9"),
                              QStringLiteral("Tall, 9:16"), QStringLiteral("Wide, 21:9")}));
    }

    /// The shortcut list underlines the text that matches a search.
    void shortcutListUnderlinesTheMatch()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/CheatsheetRow.qml")));
        const QVariantMap row{{QStringLiteral("label"), QStringLiteral("Move <window>")},
                              {QStringLiteral("triggers"), QStringList{QStringLiteral("Meta+M")}}};
        const std::unique_ptr<QObject> object(
            component.createWithInitialProperties({{QStringLiteral("modelData"), row}, {QStringLiteral("index"), 0}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        QVariant text;
        QVERIFY(QMetaObject::invokeMethod(object.get(), "markUpLabel", Q_RETURN_ARG(QVariant, text),
                                          Q_ARG(QVariant, QStringLiteral("Move <window>")),
                                          Q_ARG(QVariant, QStringList{QStringLiteral("win")})));
        QCOMPARE(text.toString(), QStringLiteral("Move &lt;<u>win</u>dow&gt;"));
    }

    /// A translucent border of the zone itself is over the wallpaper, because
    /// the fill of a Rectangle stops at its border. A dark wallpaper hides a
    /// dark edge there, so the border is an item over the whole fill.
    void snapAssistDrawsTheBorderOverTheFill()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/SnapAssistContent.qml")));
        const QVariantMap zone{{QStringLiteral("zoneId"), QStringLiteral("z")},
                               {QStringLiteral("width"), 600},
                               {QStringLiteral("height"), 400}};
        const QColor ownEdge(40, 50, 60, 90);
        const QVariantMap ownZone{{QStringLiteral("zoneId"), QStringLiteral("own")},
                                  {QStringLiteral("width"), 600},
                                  {QStringLiteral("height"), 400},
                                  {QStringLiteral("useCustomColors"), true},
                                  {QStringLiteral("borderWidth"), 5},
                                  {QStringLiteral("borderRadius"), 9},
                                  {QStringLiteral("borderColor"), ownEdge}};
        const QVariantMap window{{QStringLiteral("windowId"), QStringLiteral("w")},
                                 {QStringLiteral("appName"), QStringLiteral("App")}};
        const QColor edge(10, 20, 30, 70);
        QQuickItem parent;
        const std::unique_ptr<QObject> object(
            component.createWithInitialProperties({{QStringLiteral("parent"), QVariant::fromValue(&parent)},
                                                   {QStringLiteral("emptyZones"), QVariantList{zone, ownZone}},
                                                   {QStringLiteral("candidates"), QVariantList{window}},
                                                   {QStringLiteral("inactiveOpacity"), 0.85},
                                                   {QStringLiteral("borderWidth"), 3},
                                                   {QStringLiteral("borderRadius"), 12},
                                                   {QStringLiteral("borderColor"), edge}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        QList<QQuickItem*> borders;
        QList<QQuickItem*> open{qobject_cast<QQuickItem*>(object.get())};
        while (!open.isEmpty()) {
            QQuickItem* const item = open.takeFirst();
            open += item->childItems();
            if (item->objectName() == QLatin1String("snapAssistZoneBorder")) {
                borders.append(item);
            }
        }
        // The second zone has a border of its own.
        QCOMPARE(borders.size(), 2);
        for (const QQuickItem* border : std::as_const(borders)) {
            const bool own = border == borders.last();
            QCOMPARE(border->size(), QSizeF(600, 400));
            QCOMPARE(border->property("color").value<QColor>().alpha(), 0);
            QCOMPARE(border->property("radius").toReal(), own ? 9.0 : 12.0);
            QCOMPARE(border->parentItem()->property("radius").toReal(), own ? 9.0 : 12.0);
            QCOMPARE(QQmlProperty::read(border, QStringLiteral("border.width")).toInt(), own ? 5 : 3);
            QCOMPARE(QQmlProperty::read(border, QStringLiteral("border.color")).value<QColor>(), own ? ownEdge : edge);
            QCOMPARE(border->parentItem()->property("color").value<QColor>().alpha(), 217);
        }
    }

    /// The cards are glass only while their host draws a blur behind them.
    void cardsAreGlassOnlyOverABlur_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QVariantMap>("properties");
        const QVariantMap zone{{QStringLiteral("id"), QStringLiteral("z")},
                               {QStringLiteral("width"), 600},
                               {QStringLiteral("height"), 400},
                               {QStringLiteral("overlayDisplayMode"), 1}};
        QTest::newRow("message") << QStringLiteral("MessageOsdContent.qml") << QVariantMap{};
        QTest::newRow("picture of a zone")
            << QStringLiteral("ZoneOverlayContent.qml") << QVariantMap{{QStringLiteral("zones"), QVariantList{zone}}};
    }

    void cardsAreGlassOnlyOverABlur()
    {
        QFETCH(QString, file);
        QFETCH(QVariantMap, properties);
        QQmlEngine engine;
        const auto* const theme = engine.singletonInstance<QObject*>("Phosphor.Design", "Theme");
        QVERIFY(theme != nullptr);
        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/") + file));
        QQuickItem parent;
        properties.insert(QStringLiteral("parent"), QVariant::fromValue(&parent));
        const std::unique_ptr<QObject> object(component.createWithInitialProperties(properties));
        QVERIFY2(object, qPrintable(component.errorString()));

        QQuickItem* card = nullptr;
        QList<QQuickItem*> all{qobject_cast<QQuickItem*>(object.get())};
        for (qsizetype i = 0; i < all.size(); ++i) {
            all += all[i]->childItems();
            if (all[i]->metaObject()->indexOfProperty("backdropBlurred") >= 0) {
                QVERIFY2(card == nullptr, "one card");
                card = all[i];
            }
        }
        QVERIFY(card != nullptr);
        const auto shows = [&](const char* token) {
            const QColor color = theme->property(token).value<QColor>();
            return std::any_of(all.cbegin(), all.cend(), [&](const QQuickItem* item) {
                return item->inherits("QQuickRectangle") && (item == card || card->isAncestorOf(item))
                    && item->property("color").value<QColor>() == color;
            });
        };
        QVERIFY(theme->property("shellSurface").value<QColor>().alphaF() < 1.0f);
        QVERIFY(shows("surface"));
        QVERIFY(!shows("shellSurface"));
        QVERIFY(card->setProperty("backdropBlurred", true));
        QVERIFY(shows("shellSurface"));
        QVERIFY2(!shows("surface"), "nothing solid covers the glass");
    }

    void aModalOverlayHasTheShadeOfTheDesign_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("layout picker") << QStringLiteral("LayoutPickerContent.qml");
        QTest::newRow("cheatsheet") << QStringLiteral("CheatsheetContent.qml");
        QTest::newRow("snap assist") << QStringLiteral("SnapAssistContent.qml");
    }

    /// The screen behind a modal overlay has one shade, in each color mode.
    void aModalOverlayHasTheShadeOfTheDesign()
    {
        QFETCH(QString, file);
        QQmlEngine engine;
        auto* const theme = engine.singletonInstance<QObject*>("Phosphor.Design", "Theme");
        QVERIFY(theme != nullptr);
        QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/") + file));
        QQuickItem parent;
        parent.setSize({1600, 900});
        const std::unique_ptr<QObject> object(
            component.createWithInitialProperties({{QStringLiteral("parent"), QVariant::fromValue(&parent)},
                                                   {QStringLiteral("width"), 1600},
                                                   {QStringLiteral("height"), 900}}));
        QVERIFY2(object, qPrintable(component.errorString()));

        const auto* const overlay = qobject_cast<const QQuickItem*>(object.get());
        QVERIFY(overlay != nullptr);
        // A desktop that runs beside the test must not change the mode.
        QVERIFY(theme->setProperty("followDesktop", false));
        const std::array shades = {std::pair{QStringLiteral("dark"), QColor(QStringLiteral("#80000000"))},
                                   std::pair{QStringLiteral("light"), QColor(QStringLiteral("#330b1730"))}};
        for (const auto& [scheme, shade] : shades) {
            QVERIFY(theme->setProperty("scheme", scheme));
            // Every visible color over the whole overlay, wherever it is in the tree.
            QList<const QQuickItem*> layers;
            QList<const QQuickItem*> all{overlay};
            for (qsizetype i = 0; i < all.size(); ++i) {
                const QQuickItem* const item = all[i];
                const auto children = item->childItems();
                std::copy(children.cbegin(), children.cend(), std::back_inserter(all));
                const QColor color = item->property("color").value<QColor>();
                const QRectF area = item->mapRectToItem(overlay, item->boundingRect());
                if (item->isVisible() && color.isValid() && color.alpha() > 0
                    && area.contains(QRectF({0, 0}, overlay->size()))) {
                    layers.append(item);
                }
            }
            QCOMPARE(layers.size(), 1);
            QCOMPARE(layers.first()->property("color").value<QColor>(), shade);
            const auto opacity = [&] {
                qreal product = 1.0;
                for (const QQuickItem* item = layers.first(); item && item != &parent; item = item->parentItem()) {
                    product *= item->opacity();
                }
                return product;
            };
            QTRY_COMPARE(opacity(), 1.0);
        }
    }

    /// The name of a layout follows the text size of the user, and each row of the selector has the height of its
    /// cards.
    void theZoneSelectorHasRoomForItsNames_data()
    {
        QTest::addColumn<qreal>("textScale");
        QTest::newRow("90 percent") << 0.9;
        QTest::newRow("100 percent") << 1.0;
        QTest::newRow("115 percent") << 1.15;
    }

    void theZoneSelectorHasRoomForItsNames()
    {
        QFETCH(const qreal, textScale);
        QQmlEngine engine;
        auto* const metrics = engine.singletonInstance<QObject*>("Phosphor.Design", "Metrics");
        QVERIFY(metrics != nullptr);
        QVERIFY(metrics->setProperty("textScale", textScale));
        QQmlComponent shellComponent(
            &engine, QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/PassiveOverlayShell.qml")));
        const std::unique_ptr<QObject> shell(shellComponent.create());
        QVERIFY2(shell, qPrintable(shellComponent.errorString()));
        const QObject* const slot = shell->property("zoneSelectorSlotItem").value<QObject*>();
        QVERIFY(slot != nullptr);

        ZoneSelectorConfig config;
        config.layoutMode = static_cast<int>(ZoneSelectorLayoutMode::Vertical);
        const ZoneSelectorLayout layout = computeZoneSelectorLayout(config, QRect(0, 0, 1920, 1080), 12, {}, false,
                                                                    slot->property("labelHeight").toInt());
        QVERIFY(layout.needsScrolling);
        QVariantList layouts;
        for (int i = 0; i < 12; ++i) {
            layouts.append(QVariantMap{{QStringLiteral("id"), QString::number(i)},
                                       {QStringLiteral("displayName"), QStringLiteral("Columns")},
                                       {QStringLiteral("zones"), QVariantList{}}});
        }
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/ZoneSelectorContent.qml")));
        const std::unique_ptr<QObject> object(
            component.createWithInitialProperties({{QStringLiteral("indicatorWidth"), layout.indicatorWidth},
                                                   {QStringLiteral("indicatorHeight"), layout.indicatorHeight},
                                                   {QStringLiteral("layouts"), layouts}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        QList<const QQuickItem*> cards;
        QList<QQuickItem*> all{qobject_cast<QQuickItem*>(object.get())};
        for (qsizetype i = 0; i < all.size(); ++i) {
            all += all[i]->childItems();
            if (all[i]->property("selectedZone").isValid() && all[i]->property("previewWidth").isValid()) {
                cards.append(all[i]);
            }
        }
        QCOMPARE(cards.size(), 12);
        for (const QQuickItem* const card : cards) {
            QCOMPARE(qRound(card->implicitHeight()), layout.cellHeight);
        }
    }

    /// The fade at the edges of the scrolling list has the color of the card below it.
    void theFadeOfTheZoneSelectorIsGlassWithItsCard()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/ZoneSelectorContent.qml")));
        const std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        QQuickItem* card = nullptr;
        QList<QQuickItem*> all{qobject_cast<QQuickItem*>(object.get())};
        for (qsizetype i = 0; i < all.size() && !card; ++i) {
            all += all[i]->childItems();
            card = all[i]->metaObject()->indexOfProperty("backdropBlurred") >= 0 ? all[i] : nullptr;
        }
        QVERIFY(card != nullptr);
        const auto fadeIsOf = [&](const char* color) {
            const QColor fade = object->property("fadeColor").value<QColor>();
            const QColor body = card->property(color).value<QColor>();
            return QColor(fade.red(), fade.green(), fade.blue()) == QColor(body.red(), body.green(), body.blue());
        };
        QVERIFY(card->setProperty("glassColor", QColor(200, 10, 20, 230)));
        QVERIFY(fadeIsOf("backgroundColor"));
        QVERIFY(card->setProperty("backdropBlurred", true));
        QVERIFY(fadeIsOf("glassColor"));
    }

    /// The picture of the layout places each zone by its share of the screen, not by its pixels on the screen.
    void theLayoutPictureInAZoneShowsTheLayout()
    {
        const auto zone = [](const QString& id, int x, qreal relativeX) {
            return QVariantMap{{QStringLiteral("id"), id},
                               {QStringLiteral("isHighlighted"), id == QLatin1String("b")},
                               {QStringLiteral("x"), x},
                               {QStringLiteral("y"), 60},
                               {QStringLiteral("width"), 790},
                               {QStringLiteral("height"), 830},
                               {QStringLiteral("overlayDisplayMode"), 1},
                               {QStringLiteral("relativeGeometry"),
                                QVariantMap{{QStringLiteral("x"), relativeX},
                                            {QStringLiteral("y"), 0.0},
                                            {QStringLiteral("width"), 0.5},
                                            {QStringLiteral("height"), 1.0}}}};
        };
        const QVariantList zones{zone(QStringLiteral("a"), 8, 0.0), zone(QStringLiteral("b"), 802, 0.5)};
        QQmlEngine engine;
        QQmlComponent component(&engine,
                                QUrl(QStringLiteral("qrc:/phosphor-engine-runtime/overlay/ZoneOverlayContent.qml")));
        QQuickItem parent;
        const std::unique_ptr<QObject> object(
            component.createWithInitialProperties({{QStringLiteral("parent"), QVariant::fromValue(&parent)},
                                                   {QStringLiteral("width"), 1600},
                                                   {QStringLiteral("height"), 900},
                                                   {QStringLiteral("zones"), zones},
                                                   {QStringLiteral("previewZones"), zones}}));
        QVERIFY2(object, qPrintable(component.errorString()));

        QList<QQuickItem*> tiles;
        QList<QQuickItem*> all{qobject_cast<QQuickItem*>(object.get())};
        for (qsizetype i = 0; i < all.size(); ++i) {
            all += all[i]->childItems();
            if (all[i]->objectName() == QLatin1String("zonePreviewZone")) {
                tiles.append(all[i]);
            }
        }
        QCOMPARE(tiles.size(), 4);
        for (qsizetype i = 0; i < tiles.size(); i += 2) {
            const QQuickItem* const picture = tiles[i]->parentItem();
            QCOMPARE(tiles[i + 1]->parentItem(), picture);
            QCOMPARE(picture->width(), 120.0);
            QCOMPARE(tiles[i]->x(), 0.0);
            QCOMPARE_GE(tiles[i + 1]->x(), picture->width() / 2);
            for (const QQuickItem* const tile : {tiles[i], tiles[i + 1]}) {
                QCOMPARE_GT(tile->width(), picture->width() * 0.45);
                QCOMPARE_LE(tile->x() + tile->width(), picture->width());
                QCOMPARE(tile->height(), picture->height());
            }
        }
        // Only the zone below the pointer has the accent color, in the picture that is in this zone.
        const auto selected = [&](qsizetype i) {
            return tiles[i]->property("isZoneSelected").toBool();
        };
        QVERIFY(!selected(0) && !selected(1) && !selected(2) && selected(3));
    }

    /// Another program changes the file of a layout that a screen shows, but that is not the active one.
    void anOpenOverlayFollowsTheFileOfAnAssignedLayout()
    {
        // The assignment of a layout is a rule.
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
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
        QVERIFY(QDir().mkpath(layoutDir));
        const auto writeLayout = [&layoutDir](PhosphorZones::Layout& layout) {
            QFile file(layoutDir + QLatin1Char('/') + layout.id().toString(QUuid::WithoutBraces)
                       + QLatin1String(".json"));
            const QByteArray bytes = QJsonDocument(layout.toJson()).toJson();
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        const auto makeLayout = [](const QString& name) {
            auto layout = std::make_unique<PhosphorZones::Layout>(name);
            auto* const zone = new PhosphorZones::Zone(layout.get());
            zone->setZoneNumber(1);
            zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
            layout->addZone(zone);
            return layout;
        };
        const auto active = makeLayout(QStringLiteral("Active"));
        const auto shown = makeLayout(QStringLiteral("Shown"));
        QVERIFY(writeLayout(*active) && writeLayout(*shown));
        PhosphorRules::RuleStore rules(dir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry registry(&rules, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        registry.setActiveLayoutById(active->id());
        registry.assignLayoutById(screenId, 0, QString(), shown->id().toString());

        ShaderRegistry shaderRegistry;
        PhosphorAnimation::PhosphorProfileRegistry profileRegistry;
        auto transport = std::make_unique<OffscreenRenderControlTransport>();
        auto* const rawTransport = transport.get();
        Settings settings;
        OpenContexts contexts;
        OverlayService overlay(&screenManager, &shaderRegistry, &profileRegistry, std::move(transport),
                               std::make_unique<NullPresentationHost>());
        overlay.setSettings(&settings);
        overlay.setLayoutManager(&registry);
        overlay.setContextResolver(&contexts);
        overlay.show();
        QVERIFY(overlay.isVisible());
        QVERIFY(rawTransport->shellWindow);
        const QQuickItem* const slot = findMainOverlaySlot(rawTransport->shellWindow->contentItem());
        QVERIFY(slot);
        QTRY_COMPARE(slot->property("showNumbers").toBool(), true);

        shown->setShowZoneNumbers(false);
        QVERIFY(writeLayout(*shown));
        registry.reloadChangedFiles();
        QCOMPARE(registry.activeLayout()->id(), active->id());
        QTRY_COMPARE(slot->property("showNumbers").toBool(), false);
        // The overlay follows the edits of the new object too.
        registry.layoutById(shown->id())->setShowZoneNumbers(true);
        QTRY_COMPARE(slot->property("showNumbers").toBool(), true);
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
        const auto writeNewLayout = [&] {
            PhosphorZones::Layout layout(QStringLiteral("New"));
            auto* const zone = new PhosphorZones::Zone(&layout);
            zone->setZoneNumber(1);
            zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
            layout.addZone(zone);
            return writeFile(layoutDir + QLatin1Char('/') + layout.id().toString(QUuid::WithoutBraces)
                                 + QLatin1String(".json"),
                             QJsonDocument(layout.toJson()).toJson());
        };
        QVERIFY(writeNewLayout());
        PhosphorRules::RuleStore rules(dir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry registry(&rules, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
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

            // The zone numbers that a shader draws have the font of the plain
            // overlay: the family of the user, or the font of the design.
            {
                QQuickItem* const mainSlot = findMainOverlaySlot(offscreenWindow->contentItem());
                QVERIFY(mainSlot != nullptr);
                Settings labelSettings;
                const auto forget = qScopeGuard([&labelSettings]() {
                    labelSettings.setLabelFontFamily(QString());
                });
                labelSettings.setLabelFontFamily(QString());
                auto* const metrics = qmlEngine(mainSlot)->singletonInstance<QObject*>("Phosphor.Design", "Metrics");
                QVERIFY(metrics != nullptr);
                const QString designFont = metrics->property("fontMono").toString();
                QVERIFY(!designFont.isEmpty());
                QCOMPARE(extractLabelFontSettings(&labelSettings, mainSlot).fontFamily, designFont);
                labelSettings.setLabelFontFamily(QStringLiteral("Label Test Font"));
                QCOMPARE(extractLabelFontSettings(&labelSettings, mainSlot).fontFamily,
                         QStringLiteral("Label Test Font"));
            }

            // A selector that is open follows the text size of the user, and its size is the one that the service
            // tells the code that closes it.
            {
                QQuickItem* const selector = findZoneSelectorSlot(offscreenWindow->contentItem());
                QVERIFY(selector != nullptr);
                auto* const metrics = qmlEngine(selector)->singletonInstance<QObject*>("Phosphor.Design", "Metrics");
                QVERIFY(metrics != nullptr);
                OpenContexts contexts;
                overlayService.setContextResolver(&contexts);
                const auto reset = qScopeGuard([&overlayService, metrics]() {
                    metrics->setProperty("textScale", 1.0);
                    overlayService.setContextResolver(nullptr);
                });
                overlayService.showZoneSelector(screenId);
                QVERIFY(selector->isVisible());
                QCOMPARE(overlayService.selectorLabelHeight(screenId), 20);
                const int height = selector->property("containerHeight").toInt();
                QVERIFY(height > 0);
                QVERIFY(metrics->setProperty("textScale", 1.15));
                QCOMPARE(overlayService.selectorLabelHeight(screenId), 23);
                QCOMPARE(selector->property("containerHeight").toInt(), height + 3);

                // The next show has the size of the text size at that time.
                overlayService.hideZoneSelector();
                QTRY_VERIFY(!selector->isVisible());
                QVERIFY(metrics->setProperty("textScale", 1.0));
                overlayService.showZoneSelector(screenId);
                QCOMPARE(selector->property("containerHeight").toInt(), height);
                overlayService.hideZoneSelector();
                QTRY_VERIFY(!selector->isVisible());
            }

            // A display that is up takes the colors of a new scheme.
            // The pack stands for the border of a card, which has a tone of the text
            // color of the theme by default.
            QTemporaryDir packs;
            QVERIFY(QDir(packs.path()).mkpath(QStringLiteral("border")));
            const auto writePackFile = [&packs](const QString& name, const QByteArray& content) {
                QFile file(packs.filePath(QStringLiteral("border/") + name));
                return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
            };
            QVERIFY(writePackFile(QStringLiteral("effect.frag"), "vec4 pSurface(vec2 uv) { return vec4(0.0); }\n"));
            QVERIFY(writePackFile(QStringLiteral("metadata.json"), R"({
                "id": "border", "name": "Border", "fragmentShader": "effect.frag",
                "parameters": [
                    {"id": "activeColor", "name": "Color", "type": "color", "default": "#ff3daee9"},
                    {"id": "useThemeNeutral", "name": "Neutral", "type": "bool", "default": false}
                ]})"));
            PhosphorSurfaceShaders::SurfaceShaderRegistry surfacePacks;
            surfacePacks.addSearchPath(packs.path(), PhosphorFsLoader::LiveReload::Off);
            QVERIFY(surfacePacks.hasEffect(QStringLiteral("border")));
            overlayService.setSurfaceShaderRegistry(&surfacePacks);
            Settings settings;
            overlayService.setSettings(&settings);
            const QPalette before = QGuiApplication::palette();
            const auto restorePalette = qScopeGuard([&before]() {
                QGuiApplication::setPalette(before);
            });
            const QVariantMap zone{{QStringLiteral("id"), QStringLiteral("z1")},
                                   {QStringLiteral("zoneNumber"), 1},
                                   {QStringLiteral("relativeGeometry"),
                                    QVariantMap{{QStringLiteral("x"), 0.0},
                                                {QStringLiteral("y"), 0.0},
                                                {QStringLiteral("width"), 1.0},
                                                {QStringLiteral("height"), 1.0}}}};
            overlayService.showLayoutOsd(QStringLiteral("layout"), QStringLiteral("Focus"), QVariantList{zone},
                                         screenId, false, false, QString(), 1);
            QCoreApplication::processEvents();
            QQuickItem* const osdSlot = findOsdSlot(offscreenWindow->contentItem());
            QVERIFY(osdSlot != nullptr);
            QVERIFY(osdSlot->isVisible());
            // The host draws a blur behind the card, so the theme of the overlays must give it a glass color.
            QQuickItem* card = nullptr;
            QList<QQuickItem*> items{osdSlot};
            while (!items.isEmpty() && !card) {
                QQuickItem* const item = items.takeFirst();
                items += item->childItems();
                card = item->metaObject()->indexOfProperty("glassColor") >= 0 ? item : nullptr;
            }
            QVERIFY(card != nullptr);
            QVERIFY(card->property("glassColor").value<QColor>().alphaF() < 1.0f);
            // The blur has the corners that the decoration gives the card.
            QCOMPARE(card->property("backdropRadius"), osdSlot->property("cardCornerRadius"));
            QPalette control = before;
            control.setColor(QPalette::Button, QColor(90, 80, 70));
            QGuiApplication::setPalette(control);
            QTRY_COMPARE(osdSlot->property("inactiveColor").value<QColor>(), QColor(90, 80, 70));
            const QVariant chainBefore = osdSlot->property("decorationChain");
            QVERIFY(!chainBefore.toList().isEmpty());
            QPalette light = before;
            light.setColor(QPalette::Window, QColor(246, 246, 248));
            light.setColor(QPalette::WindowText, QColor(20, 20, 20));
            light.setColor(QPalette::Button, QColor(230, 232, 240));
            QGuiApplication::setPalette(light);
            QTRY_COMPARE(osdSlot->property("inactiveColor").value<QColor>(), QColor(230, 232, 240));
            QVERIFY(osdSlot->property("decorationChain") != chainBefore);
            overlayService.setSettings(nullptr);
            overlayService.setSurfaceShaderRegistry(nullptr);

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
                                          true, false);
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
            // The screen behind the sheet has a shade, which fades with it.
            QQuickItem* shade = nullptr;
            const auto parts = cheatsheetContent->childItems();
            for (QQuickItem* part : parts) {
                if (part->property("closing").isValid()) {
                    shade = part;
                }
            }
            QVERIFY(shade != nullptr);
            QCOMPARE(shade->size(), cheatsheetContent->size());
            QTRY_COMPARE(shade->opacity(), 1.0);

            overlayService.hideCheatsheet();
            QVERIFY(shade->property("closing").toBool());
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
