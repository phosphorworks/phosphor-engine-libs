// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The actions of the targets, as a client on a socket starts them.

#include "placementipcfixture.h"

#include <PhosphorEngine/IPlacementModePlugin.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeDescriptor.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorIpc/IpcProtocol.h>

#include <QDir>
#include <QFuture>
#include <QPromise>
#include <QRegularExpression>

using namespace PlacementIpcTest;

namespace {

using Mode = PhosphorZones::AssignmentEntry::Mode;

QString codeOf(const IpcReply& reply)
{
    return reply.isError() ? reply.errorCode : QString();
}

class IpcCustomEngine final : public PhosphorEngine::PlacementEngineBase
{
    Q_OBJECT
public:
    explicit IpcCustomEngine(QObject* parent = nullptr)
        : PhosphorEngine::PlacementEngineBase(parent)
    {
    }

    QString modeId() const override
    {
        return QStringLiteral("monocle");
    }
    QString engineId() const override
    {
        return QStringLiteral("monocle");
    }
    bool isEnabled() const noexcept override
    {
        return !m_screens.isEmpty();
    }
    bool isActiveOnScreen(const QString& screenId) const override
    {
        return m_screens.contains(screenId);
    }
    QSet<QString> activeScreens() const override
    {
        return m_screens;
    }
    void setActiveScreens(const QSet<QString>& screens) override
    {
        m_screens = screens;
    }
    bool shouldClaimContext(const PhosphorEngine::ContextClaimQuery& query) const override
    {
        return !query.contextDisabled && query.assignedModeId == QLatin1String("monocle");
    }
    void windowOpened(const QString& windowId, const QString& screenId, int, int) override
    {
        if (!m_screens.contains(screenId)) {
            return;
        }
        m_windowScreens.insert(windowId, screenId);
        if (!m_windows.contains(windowId)) {
            m_windows.append(windowId);
        }
    }
    void windowClosed(const QString& windowId) override
    {
        m_windowScreens.remove(windowId);
        m_windows.removeAll(windowId);
        m_floats.remove(windowId);
    }
    void windowFocused(const QString& windowId, const QString&) override
    {
        m_focused = windowId;
    }
    bool isWindowTracked(const QString& windowId) const override
    {
        return m_windowScreens.contains(windowId);
    }
    bool isWindowFloating(const QString& windowId) const override
    {
        return m_floats.contains(windowId);
    }
    QString heldScreenForWindow(const QString& windowId) const override
    {
        return m_windowScreens.value(windowId);
    }
    void toggleWindowFloat(const QString& windowId, const QString& screenId) override
    {
        setWindowFloat(windowId, !m_floats.contains(windowId), screenId);
    }
    void setWindowFloat(const QString& windowId, bool floating, const QString& screenId) override
    {
        if (!m_windowScreens.contains(windowId)) {
            return;
        }
        if (floating) {
            m_floats.insert(windowId);
        } else {
            m_floats.remove(windowId);
        }
        Q_EMIT windowFloatingChanged(windowId, floating,
                                     screenId.isEmpty() ? m_windowScreens.value(windowId) : screenId);
    }
    void focusInDirection(const QString&, const PhosphorEngine::NavigationContext& ctx) override
    {
        for (const QString& candidate : std::as_const(m_windows)) {
            if (candidate != ctx.windowId && m_windowScreens.value(candidate) == ctx.screenId) {
                m_focused = candidate;
                Q_EMIT activateWindowRequested(candidate);
                return;
            }
        }
        Q_EMIT navigationFeedback(false, QStringLiteral("focus"), QStringLiteral("no_target"), QString(), QString(),
                                  ctx.screenId);
    }
    void moveFocusedInDirection(const QString&, const PhosphorEngine::NavigationContext&) override
    {
    }
    void swapFocusedInDirection(const QString&, const PhosphorEngine::NavigationContext&) override
    {
    }
    void moveFocusedToPosition(int, const PhosphorEngine::NavigationContext&) override
    {
    }
    void rotateWindows(bool, const PhosphorEngine::NavigationContext&) override
    {
    }
    void reapplyLayout(const PhosphorEngine::NavigationContext&) override
    {
    }
    void retile(const QString&) override
    {
        ++m_retileCount;
    }
    void snapAllWindows(const PhosphorEngine::NavigationContext&) override
    {
    }
    void cycleFocus(bool, const PhosphorEngine::NavigationContext& ctx) override
    {
        focusInDirection(QStringLiteral("next"), ctx);
    }
    void pushToEmptyZone(const PhosphorEngine::NavigationContext&) override
    {
    }
    void restoreFocusedWindow(const PhosphorEngine::NavigationContext&) override
    {
    }
    void toggleFocusedFloat(const PhosphorEngine::NavigationContext&) override
    {
    }
    void saveState() override
    {
    }
    void loadState() override
    {
    }
    PhosphorEngine::IPlacementState* stateForScreen(const QString&) override
    {
        return nullptr;
    }
    const PhosphorEngine::IPlacementState* stateForScreen(const QString&) const override
    {
        return nullptr;
    }

    int m_retileCount = 0;

private:
    QSet<QString> m_screens;
    QHash<QString, QString> m_windowScreens;
    QStringList m_windows;
    QSet<QString> m_floats;
    QString m_focused;
};

class IpcCustomModePlugin final : public PhosphorEngine::IPlacementModePlugin
{
public:
    PhosphorEngine::PlacementModeDescriptor descriptor() const override
    {
        PhosphorEngine::PlacementModeDescriptor desc;
        desc.id = QStringLiteral("monocle");
        desc.apiVersion = PhosphorEngine::PlacementModeDescriptor::CurrentApiVersion;
        desc.name = QStringLiteral("Monocle");
        desc.order = 40;
        desc.layoutIdPrefix = QStringLiteral("monocle:");
        return desc;
    }

    std::unique_ptr<PhosphorEngine::PlacementEngineBase> createEngine(const PhosphorEngine::PlacementModeServices&,
                                                                      QObject* parent = nullptr) const override
    {
        return std::make_unique<IpcCustomEngine>(parent);
    }
};

class TestPlacementIpcWrites : public Fixture
{
    Q_OBJECT

private Q_SLOTS:
    // No action runs while the session is locked, except to hide the overlay and
    // to end the program.
    void locked()
    {
        QStringList allowed;
        for (const QLatin1StringView target :
             {Target::Placement, Target::Modes, Target::Strip, Target::Overlay, Target::Daemon}) {
            const QList<PhosphorIpc::IpcFunctionInfo> functions = m_router->functionInfo(QString(target));
            QVERIFY(!functions.isEmpty());
            for (const PhosphorIpc::IpcFunctionInfo& function : functions) {
                QVERIFY(function.lockClass);
                if (function.lockClass != PhosphorIpc::IpcLockClass::Refused) {
                    allowed.append(target + QLatin1Char('.') + function.name);
                }
            }
        }
        allowed.sort();
        QCOMPARE(
            allowed,
            QStringList({QStringLiteral("daemon.quit"), QStringLiteral("modes.list"), QStringLiteral("modes.state"),
                         QStringLiteral("overlay.hide"), QStringLiteral("placement.shortcuts"),
                         QStringLiteral("placement.status"), QStringLiteral("placement.tiles"),
                         QStringLiteral("placement.window"), QStringLiteral("placement.windows"),
                         QStringLiteral("placement.zones"), QStringLiteral("strip.get")}));
        m_host->setSessionLocked(true);
        const IpcReply reply = call(Target::Placement, QStringLiteral("snapAll"));
        QCOMPARE(codeOf(reply), QStringLiteral("SESSION_LOCKED"));
        QCOMPARE(codeOf(call(Target::Modes, QStringLiteral("invoke"), {QStringLiteral("cycle")})),
                 QStringLiteral("SESSION_LOCKED"));
        QCOMPARE(codeOf(call(Target::Modes, QStringLiteral("setScreenMode"), {kScreenA, QStringLiteral("snapping")})),
                 QStringLiteral("SESSION_LOCKED"));
        const IpcReply modesList = call(Target::Modes, QStringLiteral("list"));
        QVERIFY(!modesList.isError());
        QVERIFY(!modesList.result.toObject().contains(QLatin1StringView("rejectedPlugins")));
        QVERIFY(!call(Target::Overlay, QStringLiteral("hide")).isError());
    }

    void unknownNames()
    {
        for (const char* const name : {"activate", "toggleFloating", "promote"}) {
            QCOMPARE(codeOf(placement(name, {QStringLiteral("none|9")})), QStringLiteral("NO_WINDOW"));
            // No window has the focus.
            QCOMPARE(codeOf(placement(name, {QStringLiteral("active")})), QStringLiteral("NO_WINDOW"));
        }
        for (const char* const name : {"snapAll", "resnap", "retile", "toggleTiling", "setDropProxy"}) {
            QJsonArray args{QStringLiteral("none")};
            if (QLatin1StringView(name) == QLatin1StringView("setDropProxy")) {
                args.append(QJsonObject());
            }
            QCOMPARE(codeOf(placement(name, args)), QStringLiteral("NO_SCREEN"));
        }
        QCOMPARE(codeOf(placement("restoreSize")), QStringLiteral("NO_WINDOW"));
    }

    void activate()
    {
        const QString window = addWindow(1, kScreenA);
        QSignalSpy spy(m_runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::activateWindowRequested);
        QCOMPARE(windowOf(placement("activate", {window})), window);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), window);
    }

    void zones()
    {
        const QStringList zones = useZones(kScreenA);
        const QString window = addWindow(1, kScreenA);
        // By the number, by its text and by the ID.
        for (const QJsonValue& zone : {QJsonValue(2), QJsonValue(QStringLiteral("1")), QJsonValue(zones.at(1))}) {
            const IpcReply reply = placement("moveToZone", {window, zone});
            QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
            const QString expected = zone == QJsonValue(QStringLiteral("1")) ? zones.at(0) : zones.at(1);
            QCOMPARE(reply.result.toObject().value(QLatin1StringView("zones")).toArray(), QJsonArray{expected});
            QCOMPARE(zonesOf(window), QStringList{expected});
        }
        QCOMPARE(codeOf(placement("moveToZone", {window, 3})), QStringLiteral("NO_ZONE"));
        QCOMPARE(codeOf(placement("moveToZone", {window, QUuid::createUuid().toString()})), QStringLiteral("NO_ZONE"));
        QCOMPARE(codeOf(placement("moveToZone", {window, QString()})), QStringLiteral("INVALID_ARG"));
        QCOMPARE(codeOf(placement("moveToZone", {window, true})), QStringLiteral("INVALID_ARG"));
        QCOMPARE(codeOf(placement("moveToZone", {window, 1, QStringLiteral("none")})), QStringLiteral("NO_SCREEN"));
        QCOMPARE(zonesOf(window), QStringList{zones.at(1)});
    }

    // The ID of a zone tells the screen too.
    void zoneOfAnotherScreen()
    {
        useZones(kScreenA);
        const QStringList other = useZones(kScreenB);
        const QString window = addWindow(1, kScreenA);
        const IpcReply reply = placement("moveToZone", {window, other.at(0)});
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        QCOMPARE(zonesOf(window), QStringList{other.at(0)});
    }

    void swapInZones()
    {
        const QStringList zones = useZones(kScreenA);
        const QString first = addWindow(1, kScreenA);
        const QString second = addWindow(2, kScreenA);
        QCOMPARE(reasonOf(placement("swap", {first, second})), QStringLiteral("not_swapped"));
        placement("moveToZone", {first, 1});
        placement("moveToZone", {second, 2});
        QCOMPARE(windowOf(placement("swap", {first, second})), first);
        QCOMPARE(zonesOf(first), QStringList{zones.at(1)});
        QCOMPARE(zonesOf(second), QStringList{zones.at(0)});
        QCOMPARE(codeOf(placement("swap", {first, first})), QStringLiteral("INVALID_ARG"));
        QCOMPARE(codeOf(placement("swap", {first, QStringLiteral("none|9")})), QStringLiteral("NO_WINDOW"));
    }

    void floating()
    {
        useZones(kScreenA);
        const QString window = addWindow(1, kScreenA);
        placement("moveToZone", {window, 1});
        IpcReply reply = placement("toggleFloating", {window});
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        QCOMPARE(reply.result.toObject().value(QLatin1StringView("floating")), QJsonValue(true));
        QVERIFY(m_runtime->windowTracker()->isWindowFloating(window));
        // It floats already.
        QVERIFY(!placement("setFloating", {window, true}).isError());
        reply = placement("setFloating", {window, false});
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        QVERIFY(!m_runtime->windowTracker()->isWindowFloating(window));
    }

    void restoreSize()
    {
        useZones(kScreenA);
        const QString window = addWindow(1, kScreenA);
        m_runtime->windowTracker()->windowActivated(window, kScreenA);
        QCOMPARE(reasonOf(placement("restoreSize")), QStringLiteral("not_snapped"));
        placement("moveToZone", {window, 1});
        QCOMPARE(windowOf(placement("restoreSize")), window);
        QCOMPARE(zonesOf(window), QStringList());
    }

    // The user turned the mode of the screen off.
    void modeIsOff()
    {
        useZones(kScreenA);
        const QString window = addWindow(1, kScreenA);
        placement("moveToZone", {window, 1});
        m_runtime->settings()->setSnappingEnabled(false);
        QCoreApplication::processEvents();
        QCOMPARE(codeOf(placement("moveToZone", {window, 2})), QStringLiteral("WRONG_MODE"));
        QCOMPARE(codeOf(placement("snapAll", {kScreenA})), QStringLiteral("WRONG_MODE"));
    }

    void snapAll()
    {
        useZones(kScreenA);
        // Nothing to do is not a failure.
        QVERIFY(!placement("snapAll", {kScreenA}).isError());
        QVERIFY(!placement("resnap", {kScreenA}).isError());
        const QString window = addWindow(1, kScreenA);
        const IpcReply reply = placement("snapAll", {kScreenA});
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        QCOMPARE(reply.result.toObject().value(QLatin1StringView("screen")), QJsonValue(kScreenA));
        QVERIFY(!placement("resnap", {kScreenA}).isError());
        QCOMPARE(codeOf(placement("retile", {kScreenA})), QStringLiteral("WRONG_MODE"));
    }

    void moveToDesktop()
    {
        const QString window = addWindow(1, kScreenA);
        QSignalSpy spy(m_runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::windowWorkspaceMoveRequested);
        QCOMPARE(windowOf(placement("moveToDesktop", {window, 3})), window);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), window);
        QCOMPARE(spy.at(0).at(2).toInt(), 3);
        for (const int desktop : {0, 4, -1}) {
            QCOMPARE(codeOf(placement("moveToDesktop", {window, desktop})), QStringLiteral("NO_DESKTOP"));
        }
        QCOMPARE(spy.size(), 1);
    }

    // The user turned the layout of the screen off.
    void noLayout()
    {
        const QStringList zones = useZones(kScreenB);
        useMode(kScreenA, Mode::Snapping, PhosphorZones::NoSnappingLayout);
        const QString window = addWindow(1, kScreenA);
        QCOMPARE(reasonOf(call(Target::Overlay, QStringLiteral("show"), {kScreenA})), QStringLiteral("no_layout"));
        QVERIFY(call(Target::Placement, QStringLiteral("zones"), {kScreenA}).result.toArray().isEmpty());
        QCOMPARE(codeOf(placement("moveToZone", {window, 1})), QStringLiteral("NO_ZONE"));
        for (const char* const name : {"snapAll", "resnap"}) {
            QCOMPARE(reasonOf(placement(name, {kScreenA})), QStringLiteral("no_layout"));
            QVERIFY(!placement(name, {kScreenB}).isError());
        }
        QVERIFY(!placement("moveToZone", {window, 1, kScreenB}).isError());
        QCOMPARE(zonesOf(window), QStringList{zones.at(0)});
    }

    // Two screens with one layout have the same zones. A rule keeps the first window away from the second screen.
    void sharedLayout()
    {
        useZones(kScreenA);
        PhosphorZones::LayoutRegistry* const layouts = m_runtime->layoutManager();
        useMode(kScreenB, Mode::Snapping, layouts->layoutForScreen(kScreenA, 1, QString())->id().toString());
        const auto holder = [this](const QString& window) {
            const auto key = m_runtime->screenModeRouter()->engineFor(kScreenA)->heldKeyForWindow(window);
            return key ? key->screenId : QString();
        };
        const QString first = addWindow(1, kScreenA);
        const QString second = addWindow(2, kScreenB);
        QVERIFY(!placement("moveToZone", {first, 1}).isError());
        QVERIFY(!placement("moveToZone", {second, 1}).isError());
        QCOMPARE(windowOf(placement("swap", {first, second})), first);
        QCOMPARE(holder(first), kScreenB);
        QCOMPARE(holder(second), kScreenA);
        QCOMPARE(windowOf(placement("swap", {first, second})), first);

        using PhosphorRules::MatchExpression;
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Not there");
        rule.enabled = true;
        rule.match = MatchExpression::makeAll(
            {MatchExpression::makeLeaf(PhosphorRules::Field::Pid, PhosphorRules::Operator::Equals, 101),
             MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId, PhosphorRules::Operator::Equals, kScreenB)});
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::Exclude);
        rule.actions.append(action);
        QVERIFY(m_runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact))));
        QCoreApplication::processEvents();
        QCOMPARE(codeOf(placement("moveToZone", {first, 1, kScreenB})), QStringLiteral("REFUSED"));
        QCOMPARE(reasonOf(placement("swap", {first, second})), QStringLiteral("not_swapped"));
        // Both are where they were, so the zones alone look right.
        QCOMPARE(holder(first), kScreenA);
        QCOMPARE(holder(second), kScreenB);
        QCOMPARE(zonesOf(first).size(), 1);
        QCOMPARE(zonesOf(first), zonesOf(second));
    }

    // A window past all screens comes back with a command that names a screen.
    void zoneForAWindowPastAllScreens()
    {
        const QStringList zones = useZones(kScreenA);
        const QString window = addWindow(1, kScreenA);
        m_runtime->windowTracker()->setFrameGeometry(window, 100, 90000, 800, 600);
        QCoreApplication::processEvents();
        QCOMPARE(reasonOf(placement("moveToZone", {window, 1})), QStringLiteral("no_screen"));
        QVERIFY(!placement("moveToZone", {window, 1, kScreenA}).isError());
        QCOMPARE(zonesOf(window), QStringList{zones.at(0)});
    }

    // The window is on a desktop that the screen does not show.
    void zoneOnAHiddenDesktop()
    {
        useZones(kScreenA);
        const QString window = addWindow(1, kScreenA, 2);
        IpcReply reply = placement("moveToZone", {window, 2});
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        const auto key = m_runtime->screenModeRouter()->engineFor(kScreenA)->heldKeyForWindow(window);
        QVERIFY(key);
        QCOMPARE(key->desktop, 2);

        // The same zone on two desktops. No window can go to the desktop of the other one.
        const QString shown = addWindow(2, kScreenA);
        QVERIFY(!placement("moveToZone", {shown, 2}).isError());
        QCOMPARE(zonesOf(shown), zonesOf(window));
        QCOMPARE(reasonOf(placement("swap", {shown, window})), QStringLiteral("not_swapped"));
    }

    void placementIsOff()
    {
        useZones(kScreenA);
        useZones(kScreenB);
        const QString window = addWindow(1, kScreenA);
        QVERIFY(m_runtime->settings()->setDisabledMonitors(Mode::Snapping, {kScreenA}));
        QCoreApplication::processEvents();
        QCOMPARE(reasonOf(placement("moveToZone", {window, 1})), QStringLiteral("context_disabled"));
        QCOMPARE(reasonOf(placement("snapAll", {kScreenA})), QStringLiteral("context_disabled"));
        // It can leave.
        QVERIFY(!placement("moveToZone", {window, 1, kScreenB}).isError());
    }

    void draggedWindow()
    {
        useZones(kScreenA);
        const QString window = addWindow(1, kScreenA);
        m_runtime->windowTracker()->setInteractiveDragWindow(window);
        QCOMPARE(reasonOf(placement("moveToZone", {window, 1})), QStringLiteral("dragged"));
        QCOMPARE(reasonOf(placement("setFloating", {window, true})), QStringLiteral("dragged"));
        m_runtime->windowTracker()->setInteractiveDragWindow(QString());
        QVERIFY(!placement("moveToZone", {window, 1}).isError());
    }

    // A drop proxy belongs to its connection.
    void dropProxy()
    {
        const PhosphorEngineRuntime::DragResolver* const drags = m_runtime->dragResolver();
        namespace Key = PhosphorProtocol::Service::DropProxyKey;
        const QJsonArray rect{10, 10, 200, 100};
        const QJsonObject cell{{Key::Id, QStringLiteral("cell")}, {Key::Rect, rect}};
        const QJsonObject proxy{{Key::Rect, rect}, {Key::Cells, QJsonArray{cell}}};

        QCOMPARE(codeOf(placement("setDropProxy", {kScreenA, QJsonObject()})), QStringLiteral("INVALID_ARG"));
        QVERIFY(!drags->hasDropProxy(kScreenA));
        const IpcReply reply = placement("setDropProxy", {kScreenA, proxy});
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        QVERIFY(drags->hasDropProxy(kScreenA));

        // Another client, on another router.
        IpcRouter second;
        QVERIFY(m_host->registerOn(second));
        QVERIFY(second.start(m_dir->filePath(QStringLiteral("b.sock"))));
        auto other = std::make_unique<IpcClient>();
        QVERIFY(other->connectToServer(m_dir->filePath(QStringLiteral("b.sock"))));
        m_client.swap(other);
        QCOMPARE(codeOf(placement("setDropProxy", {kScreenA, proxy})), QStringLiteral("ACCESS_DENIED"));
        QCOMPARE(codeOf(placement("clearDropProxy", {kScreenA})), QStringLiteral("ACCESS_DENIED"));
        QVERIFY(!placement("setDropProxy", {kScreenB, proxy}).isError());
        QVERIFY(!placement("clearDropProxy", {kScreenB}).isError());
        QVERIFY(!drags->hasDropProxy(kScreenB));
        QVERIFY(!placement("setDropProxy", {kScreenB, proxy}).isError());

        // The first client goes, and only its proxy with it.
        other.reset();
        QTRY_VERIFY(!drags->hasDropProxy(kScreenA));
        QVERIFY(drags->hasDropProxy(kScreenB));
        // The monitor goes before its proxy.
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QCoreApplication::processEvents();
        QVERIFY(!placement("clearDropProxy", {kScreenB}).isError());
        QVERIFY(!drags->hasDropProxy(kScreenB));

        QVERIFY(!placement("setDropProxy", {kScreenA, proxy}).isError());
        m_host->unregister();
        QVERIFY(!drags->hasDropProxy(kScreenA));
    }

    void overlay()
    {
        QCOMPARE(codeOf(call(Target::Overlay, QStringLiteral("show"), {QStringLiteral("none")})),
                 QStringLiteral("NO_SCREEN"));
        // This engine has no display.
        useZones(kScreenA);
        QCOMPARE(reasonOf(call(Target::Overlay, QStringLiteral("show"), {kScreenA})), QStringLiteral("not_shown"));
        m_runtime->settings()->setSnappingEnabled(false);
        QCoreApplication::processEvents();
        QCOMPARE(codeOf(call(Target::Overlay, QStringLiteral("show"), {kScreenA})), QStringLiteral("WRONG_MODE"));
        m_runtime->settings()->setSnappingEnabled(true);
        QCoreApplication::processEvents();
        QVERIFY(!call(Target::Overlay, QStringLiteral("hide")).isError());
    }

    // The highlight belongs to its connection. The zones can be of any layout.
    void highlight()
    {
        const QStringList first = useZones(kScreenA);
        const QStringList second = useZones(kScreenB);
        const auto isHighlighted = [this](const QString& zone) {
            const auto layouts = m_runtime->layoutManager()->layouts();
            for (const PhosphorZones::Layout* const layout : layouts) {
                if (const PhosphorZones::Zone* const found = layout->zoneById(QUuid(zone))) {
                    return found->isHighlighted();
                }
            }
            return false;
        };
        const auto highlight = [this](const QStringList& zones) {
            return call(Target::Overlay, QStringLiteral("highlight"), {QJsonValue(QJsonArray::fromStringList(zones))});
        };
        for (const QString& zone : {first.at(0), second.at(1)}) {
            QVERIFY(!highlight({zone}).isError());
            QVERIFY(isHighlighted(zone));
        }
        QVERIFY(!isHighlighted(first.at(0)));
        QCOMPARE(codeOf(highlight({first.at(0), QStringLiteral("none")})), QStringLiteral("NO_ZONE"));
        QVERIFY(isHighlighted(second.at(1)));
        QVERIFY(!highlight({}).isError());
        QVERIFY(!isHighlighted(second.at(1)));

        QVERIFY(!highlight({first.at(0)}).isError());
        QVERIFY(isHighlighted(first.at(0)));

        // Another client cannot end it. It can highlight other zones.
        auto other = std::make_unique<IpcClient>();
        QVERIFY(other->connectToServer(m_dir->filePath(QStringLiteral("a.sock"))));
        m_client.swap(other);
        QVERIFY(!highlight({}).isError());
        QVERIFY(isHighlighted(first.at(0)));
        QVERIFY(!highlight({first.at(1)}).isError());
        QVERIFY(!isHighlighted(first.at(0)));
        other.reset();
        QTest::qWait(50);
        QVERIFY(isHighlighted(first.at(1)));
        m_client.reset();
        QTRY_VERIFY(!isHighlighted(first.at(1)));

        m_client = std::make_unique<IpcClient>();
        QVERIFY(m_client->connectToServer(m_dir->filePath(QStringLiteral("a.sock"))));
        QVERIFY(!highlight({first.at(1)}).isError());
        m_host->unregister();
        QVERIFY(!isHighlighted(first.at(1)));
    }

    // The program stops the engine, or deletes the host, while a client is there.
    void endWithAClient_data()
    {
        QTest::addColumn<bool>("isEngineFirst");
        QTest::newRow("engine") << true;
        QTest::newRow("host") << false;
    }
    void endWithAClient()
    {
        QFETCH(bool, isEngineFirst);
        const QStringList zones = useZones(kScreenA);
        namespace Key = PhosphorProtocol::Service::DropProxyKey;
        const QJsonArray rect{10, 10, 200, 100};
        const QJsonObject cell{{Key::Id, QStringLiteral("cell")}, {Key::Rect, rect}};
        const QJsonObject proxy{{Key::Rect, rect}, {Key::Cells, QJsonArray{cell}}};
        QVERIFY(!placement("setDropProxy", {kScreenA, proxy}).isError());
        QVERIFY(!call(Target::Overlay, QStringLiteral("highlight"), {QJsonValue(QJsonArray{zones.at(0)})}).isError());

        const auto isActive = [this, &zones] {
            const PhosphorZones::Zone* const zone =
                m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->zoneById(QUuid(zones.at(0)));
            return std::pair(m_runtime->dragResolver()->hasDropProxy(kScreenA), zone->isHighlighted());
        };
        QCOMPARE(isActive(), std::pair(true, true));
        if (isEngineFirst) {
            std::optional<std::pair<bool, bool>> atEnd;
            // It comes after the slot of the host. The cleanup stops the engine again.
            connect(
                m_runtime.get(), &PhosphorEngineRuntime::EngineRuntime::servicesClosing, this,
                [&atEnd, &isActive] {
                    atEnd = isActive();
                },
                static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::SingleShotConnection));
            m_runtime->stop();
            QVERIFY(atEnd);
            QCOMPARE(*atEnd, std::pair(false, false));
            m_client.reset();
            QTest::qWait(50);
        } else {
            m_host.reset();
            QCOMPARE(isActive(), std::pair(false, false));
        }
    }

    // A client that keeps an answer needs to know when it is another one.
    void eachQueryHasAnEventOrTellsWhyNot()
    {
        // They do something, and answer with the result.
        const QHash<QString, QStringList> actions{
            {QString(Target::Assignments), {QStringLiteral("apply"), QStringLiteral("applySlot")}},
            {QString(Target::Daemon), {QStringLiteral("quit")}},
            {QString(Target::Layouts), {QStringLiteral("exportFile"), QStringLiteral("edit")}},
            {QString(Target::Modes), {QStringLiteral("invoke"), QStringLiteral("setScreenMode")}},
            {QString(Target::Placement),
             {QStringLiteral("activate"), QStringLiteral("setFloating"), QStringLiteral("toggleFloating"),
              QStringLiteral("moveToZone"), QStringLiteral("moveToDesktop"), QStringLiteral("swap"),
              QStringLiteral("restoreSize"), QStringLiteral("promote"), QStringLiteral("focusDirection"),
              QStringLiteral("resizeStep"), QStringLiteral("snapAll"), QStringLiteral("resnap"),
              QStringLiteral("retile"), QStringLiteral("toggleTiling"), QStringLiteral("setDropProxy"),
              QStringLiteral("clearDropProxy")}},
            {QString(Target::Strip),
             {QStringLiteral("focus"), QStringLiteral("focusStep"), QStringLiteral("moveColumn"),
              QStringLiteral("moveToTab"), QStringLiteral("scroll"), QStringLiteral("scrollPixels"),
              QStringLiteral("toggleMaximizeToEdges"), QStringLiteral("toggleMaximizeColumn"), QStringLiteral("link"),
              QStringLiteral("unlink")}},
        };
        const QStringList targets = m_router->listTargets();
        QVERIFY(targets.contains(QString(Target::Daemon)));
        QSet<QString> all;
        for (const QString& target : targets) {
            for (const PhosphorIpc::IpcEventInfo& event : m_router->eventInfo(target)) {
                all.insert(target + QLatin1Char('.') + event.name);
            }
        }
        // An event of the same target, or `target.event`. "No event tells" has no name.
        static const QRegularExpression named(QStringLiteral("(?<!\\bNo )\\bevent (\\w+(?:\\.\\w+)?)"));
        static const QRegularExpression qualified(QStringLiteral("\\b(\\w+\\.\\w*[cC]hanged)\\b"));
        static const QRegularExpression reason(QStringLiteral("\\bNo event [^.]*(?:\\.\\w[^.]*)*, because "));
        QStringList silent;
        QStringList unknown;
        // An action that is not there, or that has an effect of its own, does not belong in the list.
        QStringList stale;
        int explained = 0;
        for (const QString& target : targets) {
            QSet<QString> told;
            QSet<QString> names;
            for (const PhosphorIpc::IpcEventInfo& event : m_router->eventInfo(target)) {
                told.insert(event.query);
                names.insert(event.name);
            }
            QStringList listed = actions.value(target);
            for (const PhosphorIpc::IpcFunctionInfo& info : m_router->functionInfo(target)) {
                if (!info.effect.has_value()) {
                    listed.removeAll(info.name);
                }
                const bool isAction = info.effect.has_value() || actions.value(target).contains(info.name);
                if (isAction || told.contains(info.name)) {
                    continue;
                }
                bool isExplained = info.description.contains(reason);
                for (const QRegularExpressionMatch& match : named.globalMatch(info.description)) {
                    const QString event = match.captured(1);
                    if (names.contains(event) || all.contains(event)) {
                        isExplained = true;
                    } else {
                        unknown.append(event);
                    }
                }
                for (const QRegularExpressionMatch& match : qualified.globalMatch(info.description)) {
                    if (!all.contains(match.captured(1))) {
                        unknown.append(match.captured(1));
                    }
                }
                explained += isExplained;
                if (!isExplained) {
                    silent.append(target + QLatin1Char('.') + info.name);
                }
            }
            for (const QString& name : std::as_const(listed)) {
                stale.append(target + QLatin1Char('.') + name);
            }
        }
        QCOMPARE(silent, QStringList());
        QCOMPARE(unknown, QStringList());
        QCOMPARE(stale, QStringList());
        QCOMPARE_GE(explained, 11);
    }

    // The answer comes before the program ends.
    void quit()
    {
        const IpcReply reply = call(Target::Daemon, QStringLiteral("quit"));
        QVERIFY(!reply.isError());
        QTRY_COMPARE(m_quits, 1);
    }

    void report()
    {
        QCOMPARE(codeOf(call(Target::Daemon, QStringLiteral("report"), {-1})), QStringLiteral("INVALID_ARG"));
        QList<IpcReply> answers;
        const auto ask = [&] {
            m_client->call(QString(Target::Daemon), QStringLiteral("report"), {30}, [&answers](const IpcReply& reply) {
                answers.append(reply);
            });
        };
        ask();
        ask();
        QTRY_COMPARE(answers.size(), 1);
        QCOMPARE(codeOf(answers.at(0)), QStringLiteral("BUSY"));
        QCOMPARE(m_sinceMinutes, 30);
        m_report->addResult(QStringLiteral("text"));
        m_report->finish();
        QTRY_COMPARE(answers.size(), 2);
        QCOMPARE(answers.at(1).result.toString(), QStringLiteral("text"));
        m_report.reset();

        // A host can give the same future again.
        m_sameReport = QtFuture::makeReadyValueFuture(QStringLiteral("same"));
        for (int i = 3; i <= 4; ++i) {
            ask();
            QTRY_COMPARE(answers.size(), i);
            QCOMPARE(answers.last().result.toString(), QStringLiteral("same"));
        }
        m_sameReport.reset();
        answers.remove(2, 2);

        // A report that fails.
        ask();
        QTRY_VERIFY(m_report);
        m_report->future().cancel();
        m_report->finish();
        QTRY_COMPARE(answers.size(), 3);
        QCOMPARE(codeOf(answers.at(2)), QStringLiteral("CALL_FAILED"));
        m_report.reset();

        // The engine stops first.
        ask();
        QTRY_VERIFY(m_report);
        m_runtime->stop();
        QTRY_COMPARE(answers.size(), 4);
        QVERIFY(answers.at(3).isError());
        m_report->finish();
        QCoreApplication::processEvents();
    }

    // A host without the functions has no target for them.
    void noDaemon()
    {
        QVERIFY(currentStatus()->capabilities.contains(Capability::SupportReport));
        QVERIFY(currentStatus()->capabilities.contains(Capability::Quit));
        const PlacementIpcHost plain(m_runtime.get(), {});
        QVERIFY(!plain.hasTarget(QString(Target::Daemon)));

        HostOptions options;
        options.quit = [] { };
        PlacementIpcHost onlyQuit(m_runtime.get(), options);
        onlyQuit.setSessionLocked(false);
        IpcRouter router;
        QVERIFY(onlyQuit.registerOn(router));
        QVERIFY(router.start(m_dir->filePath(QStringLiteral("c.sock"))));
        m_client = std::make_unique<IpcClient>();
        QVERIFY(m_client->connectToServer(m_dir->filePath(QStringLiteral("c.sock"))));
        QCOMPARE(codeOf(call(Target::Daemon, QStringLiteral("report"))), QStringLiteral("NOT_SUPPORTED"));
        QVERIFY(!currentStatus()->capabilities.contains(Capability::SupportReport));
    }

    void modeAvailabilityAndCustomMode()
    {
        // Stop the fixture runtime so sub-cases do not share config files or
        // file watchers with it.
        m_client.reset();
        m_host.reset();
        m_router.reset();
        if (m_runtime) {
            m_runtime->stop();
            m_runtime.reset();
        }

        const auto isolateXdg = [this](const QString& subDir) -> bool {
            const QString base = QDir(m_dir->path()).filePath(subDir);
            for (const char* const name : {"CONFIG", "DATA", "STATE", "CACHE"}) {
                const QString path = QDir(base).filePath(QString::fromLatin1(name));
                if (!QDir().mkpath(path)) {
                    return false;
                }
                const QByteArray variable = QByteArray("XDG_") + name + "_HOME";
                qputenv(variable.constData(), path.toUtf8());
            }
            return true;
        };

        const auto buildRuntime =
            [](QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>> plugins) -> std::unique_ptr<EngineRuntime> {
            EngineRuntime::Platform platform;
            platform.layerShell = std::make_unique<StubLayerShellTransport>();
            platform.physicalScreens = std::make_unique<FakePhysicalScreenSource>(QVector<PhysicalScreen>{
                {.name = QStringLiteral("DP-1"),
                 .identifier = kScreenA,
                 .geometry = QRect(0, 0, 2560, 1440),
                 .qscreen = nullptr},
            });
            platform.desktops = std::make_unique<FakeVirtualDesktopBackend>(2);
            platform.useGeometrySensors = false;
            platform.modePlugins = std::move(plugins);
            auto runtime = std::make_unique<EngineRuntime>(std::move(platform));
            if (!runtime->init()) {
                return nullptr;
            }
            runtime->start();
            QCoreApplication::processEvents();
            return runtime;
        };

        struct ScopedIpcSession
        {
            std::unique_ptr<PlacementIpcHost> host;
            IpcRouter router;
            IpcClient client;

            bool open(EngineRuntime& runtime, const QString& sockPath)
            {
                host = std::make_unique<PlacementIpcHost>(&runtime, HostOptions{});
                host->setSessionLocked(false);
                return host->registerOn(router) && router.start(sockPath) && client.connectToServer(sockPath);
            }
        };

        const auto syncCall = [](IpcClient& client, const QString& target, const QString& fn,
                                 const QJsonArray& args = {}) {
            std::optional<IpcReply> answer;
            client.call(target, fn, args, [&answer](const IpcReply& reply) {
                answer = reply;
            });
            if (!QTest::qWaitFor([&answer] {
                    return answer.has_value();
                })) {
                qFatal("no IPC answer");
            }
            return *answer;
        };

        // Case 1: Zero registered modes returns REFUSED (mode_unavailable) instead of crashing.
        {
            QVERIFY(isolateXdg(QStringLiteral("case-zero")));
            std::unique_ptr<EngineRuntime> zeroRuntime = buildRuntime({});
            QVERIFY(zeroRuntime != nullptr);
            ScopedIpcSession session;
            QVERIFY(session.open(*zeroRuntime, m_dir->filePath(QStringLiteral("zero.sock"))));

            const IpcReply snapAll =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("snapAll"), {kScreenA});
            QCOMPARE(reasonOf(snapAll), QStringLiteral("mode_unavailable"));
            const IpcReply resnap =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("resnap"), {kScreenA});
            QCOMPARE(reasonOf(resnap), QStringLiteral("mode_unavailable"));
            const IpcReply retile =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("retile"), {kScreenA});
            QCOMPARE(reasonOf(retile), QStringLiteral("mode_unavailable"));
            const IpcReply toggle =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("toggleTiling"), {kScreenA});
            QCOMPARE(reasonOf(toggle), QStringLiteral("mode_unavailable"));
            const IpcReply status = syncCall(session.client, QString(Target::Placement), QStringLiteral("status"));
            QVERIFY(!status.isError());
            QCOMPARE(status.result.toObject().value(QLatin1StringView("tilingEnabled")).toBool(), false);
            QCOMPARE(status.result.toObject().value(QLatin1StringView("scrollingEnabled")).toBool(), false);
            QVERIFY(!zeroRuntime->modeEnabled(Mode::Snapping));
            QVERIFY(!zeroRuntime->modeEnabled(Mode::Autotile));
            QVERIFY(!zeroRuntime->modeEnabled(Mode::Scrolling));

            zeroRuntime->stop();
        }

        // Case 2: Omitted snapping mode refuses resnap/snapAll and reports accurate modeEnabled flags.
        {
            QVERIFY(isolateXdg(QStringLiteral("case-nosnap")));
            QList<std::shared_ptr<PhosphorEngine::IPlacementModePlugin>> noSnapPlugins;
            noSnapPlugins.append(std::make_shared<IpcCustomModePlugin>());
            std::unique_ptr<EngineRuntime> noSnapRuntime = buildRuntime(std::move(noSnapPlugins));
            QVERIFY(noSnapRuntime != nullptr);
            ScopedIpcSession session;
            QVERIFY(session.open(*noSnapRuntime, m_dir->filePath(QStringLiteral("nosnap.sock"))));

            PhosphorZones::AssignmentEntry snapEntry;
            snapEntry.mode = Mode::Snapping;
            noSnapRuntime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), snapEntry);
            QCoreApplication::processEvents();

            const IpcReply resnap =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("resnap"), {kScreenA});
            QCOMPARE(reasonOf(resnap), QStringLiteral("mode_unavailable"));

            PhosphorZones::AssignmentEntry monocleEntry;
            monocleEntry.setModeId(QStringLiteral("monocle"));
            noSnapRuntime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), monocleEntry);
            QCoreApplication::processEvents();

            const IpcReply snapAll =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("snapAll"), {kScreenA});
            QCOMPARE(codeOf(snapAll), QStringLiteral("WRONG_MODE"));
            const IpcReply retile =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("retile"), {kScreenA});
            QVERIFY2(!retile.isError(), qPrintable(retile.errorMessage));
            const IpcReply status = syncCall(session.client, QString(Target::Placement), QStringLiteral("status"));
            QVERIFY(!status.isError());
            QCOMPARE(status.result.toObject().value(QLatin1StringView("tilingEnabled")).toBool(), true);
            QCOMPARE(status.result.toObject().value(QLatin1StringView("scrollingEnabled")).toBool(), false);
            QVERIFY(!noSnapRuntime->modeEnabled(Mode::Snapping));
            QVERIFY(!noSnapRuntime->modeEnabled(Mode::Autotile));
            QVERIFY(!noSnapRuntime->modeEnabled(Mode::Scrolling));

            noSnapRuntime->stop();
        }

        // Case 3: Custom fourth mode rejects snapping-only and toggleTiling verbs,
        // while retile and mode-agnostic verbs (setFloating, focusDirection) succeed.
        {
            QVERIFY(isolateXdg(QStringLiteral("case-custom")));
            auto plugins = EngineRuntime::defaultBuiltInModePlugins();
            plugins.append(std::make_shared<IpcCustomModePlugin>());
            std::unique_ptr<EngineRuntime> customRuntime = buildRuntime(std::move(plugins));
            QVERIFY(customRuntime != nullptr);
            PhosphorZones::AssignmentEntry monocleEntry;
            monocleEntry.setModeId(QStringLiteral("monocle"));
            customRuntime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), monocleEntry);
            QCoreApplication::processEvents();

            auto* customEngine = qobject_cast<IpcCustomEngine*>(customRuntime->engine(QStringLiteral("monocle")));
            QVERIFY(customEngine != nullptr);

            ScopedIpcSession session;
            QVERIFY(session.open(*customRuntime, m_dir->filePath(QStringLiteral("custom.sock"))));

            const IpcReply snapAll =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("snapAll"), {kScreenA});
            QCOMPARE(codeOf(snapAll), QStringLiteral("WRONG_MODE"));
            QVERIFY(snapAll.errorMessage.contains(QLatin1StringView("monocle")));

            const IpcReply resnap =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("resnap"), {kScreenA});
            QCOMPARE(codeOf(resnap), QStringLiteral("WRONG_MODE"));

            const IpcReply toggle =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("toggleTiling"), {kScreenA});
            QCOMPARE(codeOf(toggle), QStringLiteral("WRONG_MODE"));
            QVERIFY(toggle.errorMessage.contains(QLatin1StringView("monocle")));

            const IpcReply retile =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("retile"), {kScreenA});
            QVERIFY2(!retile.isError(), qPrintable(retile.errorMessage));
            QCOMPARE(customEngine->m_retileCount, 1);

            // Seed two tracked windows on kScreenA and verify mode-agnostic verbs work.
            namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
            const auto seedWindow = [&](const QString& instId, const QString& fullId, int x) {
                QVariantMap ext;
                ext.insert(QString(Key::PositionX), x);
                ext.insert(QString(Key::PositionY), 100);
                ext.insert(QString(Key::Width), 800);
                ext.insert(QString(Key::Height), 600);
                customRuntime->windowTracker()->setWindowMetadata(
                    instId, QStringLiteral("app"), QStringLiteral("app"), instId, QString(), 100, 1, QString(),
                    static_cast<int>(PhosphorProtocol::WindowType::Normal), ext);
                customRuntime->windowTracker()->setFrameGeometry(fullId, x, 100, 800, 600);
                customEngine->windowOpened(fullId, kScreenA, 0, 0);
            };
            const QString w1 = QStringLiteral("app|m-1");
            const QString w2 = QStringLiteral("app|m-2");
            seedWindow(QStringLiteral("m-1"), w1, 100);
            seedWindow(QStringLiteral("m-2"), w2, 950);
            customRuntime->windowTracker()->windowActivated(w1, kScreenA);
            QCoreApplication::processEvents();

            const IpcReply floatOn =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("setFloating"), {w1, true});
            QVERIFY2(!floatOn.isError(), qPrintable(floatOn.errorMessage));
            QVERIFY(customRuntime->windowTracker()->isWindowFloating(w1));

            const IpcReply floatOff =
                syncCall(session.client, QString(Target::Placement), QStringLiteral("setFloating"), {w1, false});
            QVERIFY2(!floatOff.isError(), qPrintable(floatOff.errorMessage));
            QVERIFY(!customRuntime->windowTracker()->isWindowFloating(w1));

            const IpcReply focusRight = syncCall(session.client, QString(Target::Placement),
                                                 QStringLiteral("focusDirection"), {QStringLiteral("right"), kScreenA});
            QVERIFY2(!focusRight.isError(), qPrintable(focusRight.errorMessage));
            QCOMPARE(focusRight.result.toObject().value(QLatin1StringView("windowId")).toString(), w2);

            customRuntime->stop();
        }
    }

private:
    HostOptions hostOptions() override
    {
        m_quits = 0;
        m_report.reset();
        HostOptions options = Fixture::hostOptions();
        options.quit = [this] {
            ++m_quits;
        };
        options.supportReport = [this](int sinceMinutes) {
            m_sinceMinutes = sinceMinutes;
            if (m_sameReport) {
                return *m_sameReport;
            }
            m_report = std::make_unique<QPromise<QString>>();
            m_report->start();
            return m_report->future();
        };
        return options;
    }

    IpcReply placement(const char* function, const QJsonArray& args = {})
    {
        return call(Target::Placement, QString::fromLatin1(function), args);
    }
    static QString windowOf(const IpcReply& reply)
    {
        return reply.isError() ? reply.errorCode + QLatin1Char(' ') + reply.errorMessage
                               : reply.result.toObject().value(QLatin1StringView("windowId")).toString();
    }
    /// Empty for another error than REFUSED.
    static QString reasonOf(const IpcReply& reply)
    {
        return reply.errorCode == Error::Refused ? reply.errorDetail.value(Error::Reason).toString() : QString();
    }
    QStringList zonesOf(const QString& window)
    {
        return m_runtime->windowTracker()->getMultiZoneForWindow(window);
    }
    /// The result is the ID.
    QString addWindow(int number, const QString& screen, int desktop = 1)
    {
        namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
        const QRect frame(screen == kScreenA ? 100 : 2700, 100 + number * 10, 800, 600);
        const QString instance = QString::number(number);
        const QString id = kApp + QLatin1Char('|') + instance;
        m_runtime->windowTracker()->setWindowMetadata(instance, kApp, kApp, QStringLiteral("Text"), QString(),
                                                      100 + number, desktop, QString(),
                                                      static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                                      {{QString(Key::Width), frame.width()},
                                                       {QString(Key::Height), frame.height()},
                                                       {QString(Key::PositionX), frame.x()},
                                                       {QString(Key::PositionY), frame.y()}});
        m_runtime->windowTracker()->setFrameGeometry(id, frame.x(), frame.y(), frame.width(), frame.height());
        m_runtime->tilingService()->windowOpened(id, screen, 0, 0);
        QCoreApplication::processEvents();
        return id;
    }

    int m_quits = 0;
    int m_sinceMinutes = 0;
    std::unique_ptr<QPromise<QString>> m_report;
    std::optional<QFuture<QString>> m_sameReport;
};

} // namespace

QTEST_MAIN(TestPlacementIpcWrites)
#include "test_placement_ipc_writes.moc"
