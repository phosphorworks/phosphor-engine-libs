// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The target `bridge` of a host whose compositor is another process.

#include "placementipcfixture.h"

#include "../src/bridge/parentpid.h"

#include <PhosphorPlacementIpc/BridgeSignals.h>
#include <PhosphorPlacementIpc/BridgeValues.h>
#include <PhosphorPlacementIpc/CompositorProcess.h>
#include <PhosphorPlacementIpc/IpcPlacementTransport.h>

#include <PhosphorEngineRuntime/DmabufThumbnail.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EnginePlacementTransport.h>
#include <PhosphorEngineRuntime/OverlayControlService.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorIpc/IpcDescriptorChannel.h>
#include <PhosphorIpc/UniqueFd.h>
#include <PhosphorProtocol/BridgeMarshalling.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/DragTypes.h>

#include <QDBusUnixFileDescriptor>
#include <QProcess>

#include <array>
#include <cstring>
#include <functional>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

using namespace PlacementIpcTest;
using PhosphorCompositor::TransportReply;
using PhosphorIpc::UniqueFd;
namespace Interface = PhosphorProtocol::Service::Interface;

namespace PlacementIpcBridgeTest {

/// Keeps what it knows about the last picture.
class PictureHost final : public PhosphorEngineRuntime::ISurfacePresentationHost
{
public:
    struct Last
    {
        int count = 0;
        PhosphorEngineRuntime::DmabufThumbnailDesc desc;
        ino_t picture = 0;
        ino_t fence = 0;
    };
    explicit PictureHost(Last* last)
        : m_last(last)
    {
    }
    RenderBackend renderBackend() const override
    {
        return {};
    }
    void configureQmlEngine(QQmlEngine&) override
    {
    }
    bool thumbnailImportReady() override
    {
        return true;
    }
    bool importThumbnail(const QString&, const PhosphorEngineRuntime::DmabufThumbnailDesc& desc,
                         RevealThumbnail) override
    {
        const auto inodeOf = [](int file) {
            struct stat state{};
            return ::fstat(file, &state) == 0 ? state.st_ino : 0;
        };
        *m_last = {m_last->count + 1, desc, inodeOf(desc.fd), inodeOf(desc.fenceFd)};
        return true;
    }
    QString thumbnailUrlFor(const QString&) const override
    {
        return {};
    }
    void clearThumbnails() override
    {
    }

private:
    Last* const m_last;
};

/// The slots of a compositor.
class Compositor : public QObject
{
    Q_OBJECT
public:
    QStringList log;

public Q_SLOTS:
    void floatingChanged(const QString& window, bool floating, const QString&)
    {
        log.append(QStringLiteral("floating %1 %2").arg(window).arg(floating));
    }
};

/// A process with a child and a grandchild that listens on a socket.
class ProcessTree
{
public:
    ProcessTree(const QString& directory, const QString& name)
    {
        const QString program = directory + QLatin1Char('/') + name;
        const QString path = directory + QStringLiteral("/wayland");
        QFile::remove(program);
        QFile::remove(path);
        if (!QFile::copy(QStringLiteral(PROCESS_TREE_PROGRAM), program)) {
            return;
        }
        m_process.start(program, {path});
        if (!m_process.waitForReadyRead()) {
            return;
        }
        const QList<QByteArray> ids = m_process.readLine().trimmed().split(' ');
        child = ids.value(0).toLongLong();
        grandchild = ids.value(1).toLongLong();
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const QByteArray bytes = QFile::encodeName(path);
        if (static_cast<std::size_t>(bytes.size()) >= sizeof(address.sun_path)) {
            return;
        }
        std::memcpy(address.sun_path, bytes.constData(), static_cast<std::size_t>(bytes.size()));
        m_socket.reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
        isReady = child > 0 && grandchild > 0
            && ::connect(m_socket.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    }
    ~ProcessTree()
    {
        m_process.closeWriteChannel();
        m_process.waitForFinished();
    }
    Q_DISABLE_COPY_MOVE(ProcessTree)

    qint64 pid() const
    {
        return m_process.processId();
    }
    int socket() const
    {
        return m_socket.get();
    }

    bool isReady = false;
    qint64 child = 0;
    qint64 grandchild = 0;

private:
    QProcess m_process;
    UniqueFd m_socket;
};

} // namespace PlacementIpcBridgeTest

using namespace PlacementIpcBridgeTest;

class TestPlacementIpcBridge : public Fixture
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        m_compositorPid = ::getpid();
        m_picture = {};
        Fixture::init();
    }
    void cleanup()
    {
        m_transport.reset();
        Fixture::cleanup();
    }

    void everythingHasADescription()
    {
        QCOMPARE(m_router->functionsWithoutClass(), QStringList());
        QCOMPARE(m_router->withoutDescription(), QStringList());
        QVERIFY(m_router->listTargets().contains(QString(Target::Bridge)));
        const std::optional<PlacementStatus> status = currentStatus();
        QVERIFY(status);
        QVERIFY(!status->inProcess);
        QVERIFY(status->capabilities.contains(QString(Capability::Bridge)));
        QCOMPARE(m_router->maxRequestLineBytes(), BridgeRequestLineBytes);
    }

    /// The engine sends each signal of the table, with the arguments of the table.
    void eachSignalIsDeclared()
    {
        PhosphorEngineRuntime::EnginePlacementTransport transport(m_runtime.get());
        const QHash<QString, const QObject*> senders{{QString(Interface::LayoutRegistry), m_runtime->layoutService()},
                                                     {QString(Interface::Overlay), m_runtime->overlayControlService()},
                                                     {QString(Interface::Rules), m_runtime->ruleService()},
                                                     {QString(Interface::Screen), &transport},
                                                     {QString(Interface::Scrolling), m_runtime->scrollingService()},
                                                     {QString(Interface::Settings), m_runtime->settingsService()},
                                                     {QString(Interface::Tiling), m_runtime->tilingService()},
                                                     {QString(Interface::WindowDrag), m_runtime->dragResolver()},
                                                     {QString(Interface::WindowTracking), m_runtime->windowTracker()}};
        for (const BridgeSignal& declared : bridgeSignals()) {
            QVERIFY2(transport.observeSignal(QString(declared.interface), QString(declared.name),
                                             [](const QVariantList&) { }),
                     declared.signature);
            const QObject* const sender = senders.value(QString(declared.interface));
            QVERIFY2(sender, declared.signature);
            QVERIFY2(sender->metaObject()->indexOfSignal(declared.signature) >= 0, declared.signature);
        }
    }

    void onlyTheCompositor()
    {
        const QString open = QStringLiteral("open");
        const QString run = QStringLiteral("call");
        const QJsonArray sticky{QString(Interface::WindowTracking), QStringLiteral("getFloatingWindows"), QJsonArray()};
        m_compositorPid = 1;
        QCOMPARE(faultOf(call(Target::Bridge, open, {bridgeOf(kVersion)})), QStringLiteral("ACCESS_DENIED"));
        QCOMPARE(faultOf(call(Target::Bridge, run, sticky)), QStringLiteral("ACCESS_DENIED"));
        QVERIFY(!m_runtime->hasCompositor());
        // The other targets are for each client.
        QVERIFY(currentStatus());

        m_compositorPid = ::getpid();
        QCOMPARE(faultOf(call(Target::Bridge, run, sticky)), QStringLiteral("NOT_COMPOSITOR"));
        const IpcReply opened = call(Target::Bridge, open, {bridgeOf(kVersion)});
        QCOMPARE(faultOf(opened), kNoFault);
        QCOMPARE(opened.result.toObject().value(QLatin1StringView("apiVersion")).toInt(), kVersion);
        QVERIFY(m_runtime->hasCompositor());
        QCOMPARE(faultOf(call(Target::Bridge, run, sticky)), kNoFault);

        // A host with no check has no bridge.
        PlacementIpcHost other(m_runtime.get(), HostOptions{.mode = HostOptions::Mode::ExternalBridge});
        other.setSessionLocked(false);
        IpcCallInfo info;
        info.target = QString(Target::Bridge);
        info.function = open;
        info.connectionId = 1;
        info.connectionPid = ::getpid();
        const IpcAccess access = other.checkAccess(info);
        QCOMPARE(access.kind, IpcAccess::Kind::Deny);
        QCOMPARE(access.code, QStringLiteral("ACCESS_DENIED"));
    }

    void wrongBridge()
    {
        const QString open = QStringLiteral("open");
        const auto changed = [](const QString& member, const QJsonValue& value) {
            QJsonObject bridge = bridgeOf(kVersion);
            bridge.insert(member, value);
            return QJsonArray{bridge};
        };
        const QString version = QStringLiteral("apiVersion");
        const QString capabilities = QStringLiteral("capabilities");
        QCOMPARE(faultOf(call(Target::Bridge, open, changed(QStringLiteral("name"), QString()))),
                 QStringLiteral("INVALID_ARG bridge name"));
        for (const QJsonValue& value : {QJsonValue(QStringLiteral("3")), QJsonValue(1.5), QJsonValue()}) {
            QCOMPARE(faultOf(call(Target::Bridge, open, changed(version, value))),
                     QStringLiteral("INVALID_ARG bridge apiVersion"));
        }
        QCOMPARE(faultOf(call(Target::Bridge, open, changed(capabilities, 1))),
                 QStringLiteral("INVALID_ARG bridge capabilities"));
        QCOMPARE(faultOf(call(Target::Bridge, open, changed(capabilities, QJsonArray{QStringLiteral("a"), 1}))),
                 QStringLiteral("INVALID_ARG bridge 1 capabilities"));
        QVERIFY(!m_runtime->hasCompositor());

        // A refusal leaves the bridge that there is.
        connectCompositor();
        const IpcReply old = call(Target::Bridge, open, {bridgeOf(0)});
        QCOMPARE(faultOf(old), QStringLiteral("VERSION"));
        QCOMPARE(old.errorDetail.value(QLatin1StringView("apiVersion")).toInt(), kVersion);
        QVERIFY(ask(Interface::WindowTracking, QStringLiteral("getFloatingWindows")).ok);
    }

    void eachSetting()
    {
        connectCompositor();
        const QStringList keys = m_runtime->settingsService()->getSettingKeys();
        QVERIFY(keys.size() > 50);
        PhosphorEngineRuntime::EnginePlacementTransport direct(m_runtime.get());
        for (const QString& key : keys) {
            const TransportReply expected =
                direct.call(QString(Interface::Settings), QStringLiteral("getSetting"), {key});
            const TransportReply reply = ask(Interface::Settings, QStringLiteral("getSetting"), {key});
            QVERIFY2(reply.ok, qPrintable(key + QStringLiteral(": ") + reply.errorMessage));
            QCOMPARE(bridgeValueToJson(reply.unwrappedAt(0)), bridgeValueToJson(expected.unwrappedAt(0)));
        }
    }

    void signalsOfACallComeBeforeItsAnswer()
    {
        QVERIFY(m_transport == nullptr);
        makeTransport(m_transport, m_compositor);
        m_transport->start();
        QTRY_VERIFY(m_transport->isConnected());
        QVERIFY(registerBridge(*m_transport).ok);
        QVERIFY(m_runtime->hasCompositor());

        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        QCOMPARE(m_compositor.log, QStringList());
        m_transport->callAsync(&m_compositor, QString(Interface::WindowTracking),
                               QStringLiteral("setWindowFloatingForScreen"), {kWindow, kScreenA, true},
                               [this](const TransportReply& reply) {
                                   m_compositor.log.append(reply.ok ? QStringLiteral("answer") : reply.errorMessage);
                               });
        QTRY_VERIFY(m_compositor.log.contains(QStringLiteral("answer")));
        QCOMPARE(m_compositor.log,
                 QStringList({QStringLiteral("floating %1 1").arg(kWindow), QStringLiteral("answer")}));
        // The events of the bridge go to no other client.
        QVERIFY(m_events.isEmpty());
    }

    void errorsOfTheEngine()
    {
        connectCompositor();
        const TransportReply method = ask(Interface::WindowTracking, QStringLiteral("other"));
        QVERIFY(method.isUnknownMethod());
        QCOMPARE(ask(Interface::WindowTracking, QStringLiteral("isWindowFloating")).errorName,
                 QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
        QVERIFY(!ask(QLatin1StringView("org.example.Other"), QStringLiteral("a")).ok);

        // The codes on the socket. This connection becomes the bridge.
        QCOMPARE(faultOf(call(Target::Bridge, QStringLiteral("open"), {bridgeOf(kVersion)})), kNoFault);
        const auto fault = [this](const QString& name, const QJsonArray& args, QLatin1StringView interface) {
            return faultOf(call(Target::Bridge, QStringLiteral("call"), {QString(interface), name, args}));
        };
        QCOMPARE(fault(QStringLiteral("other"), {}, Interface::WindowTracking), QStringLiteral("NOT_SUPPORTED"));
        QCOMPARE(fault(QStringLiteral("isWindowFloating"), {}, Interface::WindowTracking),
                 QStringLiteral("INVALID_ARG"));
        QCOMPARE(fault(QStringLiteral("isWindowFloating"), {1.5}, Interface::WindowTracking),
                 QStringLiteral("INVALID_ARG args 0"));
        QCOMPARE(fault(QStringLiteral("registerBridge"), {QStringLiteral("a"), QStringLiteral("9"), QJsonArray()},
                       Interface::CompositorBridge),
                 QStringLiteral("NOT_SUPPORTED"));
    }

    void lockedSession()
    {
        connectCompositor();
        m_host->setSessionLocked(true);
        QVERIFY(ask(Interface::WindowTracking, QStringLiteral("setWindowSticky"), {kWindow, true}).ok);
        // Another connection of the same process has the lock.
        QCOMPARE(faultOf(call(Target::Placement, QStringLiteral("toggleFloating"), {kWindow})),
                 QStringLiteral("SESSION_LOCKED"));
        // A compositor that starts again behind the lock.
        QCOMPARE(faultOf(call(Target::Bridge, QStringLiteral("open"), {bridgeOf(kVersion)})), kNoFault);
    }

    void anotherBridge()
    {
        connectCompositor();
        std::unique_ptr<IpcPlacementTransport> second;
        Compositor other;
        makeTransport(second, other);
        second->start();
        QTRY_VERIFY(second->isConnected());
        QVERIFY(registerBridge(*second).ok);
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        QVERIFY(ask(*second, Interface::WindowTracking, QStringLiteral("setWindowFloatingForScreen"),
                    {kWindow, kScreenA, true})
                    .ok);
        QCOMPARE(other.log, QStringList{QStringLiteral("floating %1 1").arg(kWindow)});
        QCOMPARE(ask(Interface::WindowTracking, QStringLiteral("getFloatingWindows")).errorName,
                 QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
        QCOMPARE(m_compositor.log, QStringList());

        // The end of the first one changes nothing for the second one.
        m_transport.reset();
        QTRY_COMPARE(m_router->connectionCount(), 2);
        QVERIFY(m_runtime->hasCompositor());
        second.reset();
        QTRY_VERIFY(!m_runtime->hasCompositor());
    }

    void lostConnection()
    {
        connectCompositor();
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        const TransportReply drag =
            ask(Interface::WindowDrag, QStringLiteral("beginDrag"), {kWindow, 100, 100, 800, 600, kScreenA, 1});
        QVERIFY(drag.ok);
        QVERIFY(m_runtime->dragResolver()->isDragSessionActive());
        m_transport->stop();
        QTRY_VERIFY(!m_runtime->hasCompositor());
        QVERIFY(!m_runtime->dragResolver()->isDragSessionActive());
        // It comes back.
        m_transport->start();
        QTRY_VERIFY(m_transport->isConnected());
        QVERIFY(registerBridge(*m_transport).ok);
        QVERIFY(m_runtime->hasCompositor());
        // The host goes before its bridge.
        m_host.reset();
        QVERIFY(!m_runtime->hasCompositor());
    }

    void engineThatStopsWithABridge()
    {
        connectCompositor();
        m_runtime->stop();
        QVERIFY(!m_runtime->hasCompositor());
        const TransportReply reply = ask(Interface::WindowTracking, QStringLiteral("getFloatingWindows"));
        QCOMPARE(reply.errorName, QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown"));
    }

    /// A host has a router for each of its sockets.
    void secondRouter()
    {
        IpcRouter second;
        second.setAccessCheck([this](const IpcCallInfo& info) {
            return m_host->checkAccess(info);
        });
        QVERIFY(m_host->registerOn(second));
        QVERIFY(second.start(m_dir->filePath(QStringLiteral("b.sock"))));
        makeTransport(m_transport, m_compositor, QStringLiteral("b.sock"));
        m_transport->start();
        QTRY_VERIFY(m_transport->isConnected());
        QVERIFY(registerBridge(*m_transport).ok);
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        QVERIFY(
            ask(Interface::WindowTracking, QStringLiteral("setWindowFloatingForScreen"), {kWindow, kScreenA, true}).ok);
        QCOMPARE(m_compositor.log, QStringList{QStringLiteral("floating %1 1").arg(kWindow)});
        m_transport->stop();
        QTRY_VERIFY(!m_runtime->hasCompositor());
    }

    void pictureOfAWindow()
    {
        connectCompositor();
        const auto file = [this](const QString& name) {
            return UniqueFd(
                ::open(QFile::encodeName(m_dir->filePath(name)).constData(), O_CREAT | O_RDWR | O_CLOEXEC, 0600));
        };
        const auto inodeOf = [](const UniqueFd& descriptor) {
            struct stat state{};
            return ::fstat(descriptor.get(), &state) == 0 ? state.st_ino : 0;
        };
        const UniqueFd picture = file(QStringLiteral("picture"));
        const UniqueFd fence = file(QStringLiteral("fence"));
        QVERIFY(picture.isValid() && fence.isValid());
        // More than a double can hold.
        const qulonglong modifier = 0x0300000000606015;
        const auto send = [&](const QVariant& first, const QVariant& second) {
            return ask(Interface::Overlay, QStringLiteral("setWindowThumbnailDmabuf"),
                       {QStringLiteral("{33333333-3333-3333-3333-333333333333}"), 64, 32, uint{0x34325241}, modifier,
                        uint{256}, uint{16}, first, second});
        };
        const auto descriptor = [](const UniqueFd& from) {
            return QVariant::fromValue(QDBusUnixFileDescriptor(from.get()));
        };
        const TransportReply reply = send(descriptor(picture), descriptor(fence));
        QVERIFY2(reply.ok, qPrintable(reply.errorMessage));
        QCOMPARE(reply.values, (QVariantList{true, false}));
        QCOMPARE(m_picture.count, 1);
        QCOMPARE(m_picture.picture, inodeOf(picture));
        QCOMPARE(m_picture.fence, inodeOf(fence));
        QCOMPARE(m_picture.desc.modifier, modifier);
        QCOMPARE(m_picture.desc.stride, 256u);
        QCOMPARE(m_picture.desc.offset, 16u);
        // The host closed its copies.
        QVERIFY(::fcntl(m_picture.desc.fd, F_GETFD) < 0 || m_picture.desc.fd == picture.get()
                || m_picture.desc.fd == fence.get());

        QVERIFY(send(descriptor(picture), QVariant::fromValue(QDBusUnixFileDescriptor())).ok);
        QCOMPARE(m_picture.count, 2);
        QCOMPARE(m_picture.desc.fenceFd, -1);
        // A number can name a descriptor of the host.
        QCOMPARE(send(picture.get(), -1).errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
        QCOMPARE(send(descriptor(picture), uint{0}).errorName,
                 QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
        QCOMPARE(m_picture.count, 2);

        QCOMPARE(faultOf(call(Target::Bridge, QStringLiteral("open"), {bridgeOf(kVersion)})), kNoFault);
        const QJsonObject unknown = BridgeDescriptor{.token = QStringLiteral("a"), .index = 0}.toJson().toObject();
        QCOMPARE(faultOf(call(Target::Bridge, QStringLiteral("call"),
                              {QString(Interface::Overlay), QStringLiteral("setWindowThumbnailDmabuf"),
                               QJsonArray{1, unknown}})),
                 QStringLiteral("INVALID_ARG args 1"));
        // The engine gets each descriptor of a message one time.
        PhosphorIpc::IpcDescriptorClient sender(m_dir->filePath(QStringLiteral("d.sock")));
        const int number = picture.get();
        const QJsonValue sent = BridgeDescriptor{.token = sender.send({&number, 1}), .index = 0}.toJson();
        QCOMPARE(faultOf(call(Target::Bridge, QStringLiteral("call"),
                              {QString(Interface::Overlay), QStringLiteral("setWindowThumbnailDmabuf"),
                               QJsonArray{sent, sent}})),
                 QStringLiteral("INVALID_ARG args 1"));
        QCOMPARE(m_picture.count, 2);
    }

    void processOfTheCompositor_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("trustsChildren");
        QTest::addColumn<bool>("isReplaced");
        QTest::newRow("compositor") << QStringLiteral("kwin_wayland") << false << false;
        QTest::newRow("wrapper") << QStringLiteral("kwin_wayland_wrapper") << true << false;
        QTest::newRow("wrapper of Nix") << QStringLiteral(".kwin_wayland_wrapper-wrapped") << true << false;
        QTest::newRow("wrapper after an update") << QStringLiteral("kwin_wayland_wrapper") << true << true;
    }
    void processOfTheCompositor()
    {
        QFETCH(const QString, name);
        QFETCH(const bool, trustsChildren);
        const ProcessTree tree(m_dir->path(), name);
        QVERIFY(tree.isReady);
        QFETCH(const bool, isReplaced);
        if (isReplaced) {
            QVERIFY(QFile::remove(m_dir->filePath(name)));
        }
        const CompositorProcess compositor = compositorAt(tree.socket());
        QCOMPARE(compositor.pid, tree.pid());
        QCOMPARE(compositor.trustsChildren, trustsChildren);
        QVERIFY(isCompositor(compositor, tree.pid()));
        QCOMPARE(isCompositor(compositor, tree.child), trustsChildren);
        QVERIFY(!isCompositor(compositor, tree.grandchild));
        QVERIFY(!isCompositor(compositor, ::getpid()));
        QVERIFY(!isCompositor(compositor, ::getppid()));
        for (const qint64 wrong : {0, -1}) {
            QVERIFY(!isCompositor(compositor, wrong));
        }
    }

    void noCompositor()
    {
        QCOMPARE(compositorAt(-1).pid, 0);
        std::array<int, 2> pipe{};
        QCOMPARE(::pipe(pipe.data()), 0);
        const UniqueFd read(pipe[0]);
        const UniqueFd write(pipe[1]);
        QCOMPARE(compositorAt(read.get()).pid, 0);
        QVERIFY(!isCompositor({}, 0));
        QVERIFY(!isCompositor({}, 1));
        QVERIFY(!isCompositor({.pid = 0, .trustsChildren = true}, 1));
        // This program has no Wayland connection.
        QCOMPARE(WaylandCompositor().current().pid, 0);
        QVERIFY(!waylandCompositorCheck()(::getpid()));
    }

    void nameOfTheWrapper()
    {
        for (const char* const name : {"kwin_wayland_wrapper", ".kwin_wayland_wrapper-wrapped"}) {
            QVERIFY2(isKwinWaylandWrapper(QString::fromLatin1(name)), name);
        }
        for (const char* const name :
             {"", "kwin_wayland", "kwin_wayland_wrapper2", "xkwin_wayland_wrapper", ".kwin_wayland-wrapped",
              "kwin_wayland_wrapper-wrapped", ".kwin_wayland_wrapper", "/usr/bin/kwin_wayland_wrapper",
              "KWIN_WAYLAND_WRAPPER", "kwin_wayland_wrapper (deleted)"}) {
            QVERIFY2(!isKwinWaylandWrapper(QString::fromLatin1(name)), name);
        }
    }

    void parentInTheStatusOfAProcess()
    {
        const std::string_view normal =
            "Name:\tkwin_wayland\n"
            "Umask:\t0022\n"
            "State:\tS (sleeping)\n"
            "Tgid:\t4321\n"
            "Ngid:\t0\n"
            "Pid:\t4321\n"
            "PPid:\t1234\n"
            "TracerPid:\t0\n";
        QCOMPARE(parseParentPidFromStatus(normal), 1234u);

        // Trailing spaces, CRLF, and EOF without newline.
        QCOMPARE(parseParentPidFromStatus("PPid:  9876  \r\n"), 9876u);
        QCOMPARE(parseParentPidFromStatus("Pid:\t1\nPPid:\t42"), 42u);

        // Malformed, missing, signed, prefix lookalike, and overflowing values.
        QCOMPARE(parseParentPidFromStatus(""), 0u);
        QCOMPARE(parseParentPidFromStatus("Name:\tfoo\nPid:\t1\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("MyPPid:\t123\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t-5\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t+5\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t12abc\n"), 0u);
        QCOMPARE(parseParentPidFromStatus("PPid:\t99999999999999999999\n"), 0u);
    }

protected:
    HostOptions hostOptions() override
    {
        return {.mode = HostOptions::Mode::ExternalBridge,
                .hostName = QStringLiteral("test"),
                .hostVersion = QStringLiteral("1.2"),
                .isCompositor =
                    [this](qint64 pid) {
                        return pid == m_compositorPid;
                    },
                .descriptorSocket = m_dir->filePath(QStringLiteral("d.sock"))};
    }
    std::unique_ptr<PhosphorEngineRuntime::ISurfacePresentationHost> presentation() override
    {
        return std::make_unique<PictureHost>(&m_picture);
    }

private:
    static constexpr int kVersion = PhosphorProtocol::Service::ApiVersion;

    static QJsonObject bridgeOf(int version)
    {
        return {{QStringLiteral("name"), QStringLiteral("kwin")},
                {QStringLiteral("apiVersion"), version},
                {QStringLiteral("capabilities"), QJsonArray{QStringLiteral("borderless")}}};
    }
    void makeTransport(std::unique_ptr<IpcPlacementTransport>& transport, Compositor& compositor,
                       const QString& socket = QStringLiteral("a.sock"))
    {
        compositor.log.clear();
        transport = std::make_unique<IpcPlacementTransport>(m_dir->filePath(socket));
        QVERIFY(transport->connectSignal(QString(Interface::WindowTracking), QStringLiteral("windowFloatingChanged"),
                                         &compositor, SLOT(floatingChanged(QString, bool, QString))));
    }
    void connectCompositor()
    {
        makeTransport(m_transport, m_compositor);
        m_transport->start();
        QTRY_VERIFY(m_transport->isConnected());
        const TransportReply reply = registerBridge(*m_transport);
        QVERIFY(reply.ok);
        QVERIFY(reply.argAt<PhosphorProtocol::BridgeRegistrationResult>(0).sessionId != QLatin1String("REJECTED"));
        QCoreApplication::processEvents();
    }
    static TransportReply ask(IpcPlacementTransport& transport, QLatin1StringView interface, const QString& method,
                              const QVariantList& args)
    {
        std::optional<TransportReply> answer;
        transport.callAsync(nullptr, QString(interface), method, args, [&answer](const TransportReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })) {
            qFatal("no answer");
        }
        return *answer;
    }
    TransportReply ask(QLatin1StringView interface, const QString& method, const QVariantList& args = {})
    {
        return ask(*m_transport, interface, method, args);
    }
    static TransportReply registerBridge(IpcPlacementTransport& transport)
    {
        return ask(transport, Interface::CompositorBridge, QStringLiteral("registerBridge"),
                   {QStringLiteral("kwin"), QString::number(kVersion), QStringList{QStringLiteral("borderless")}});
    }

    qint64 m_compositorPid = 0;
    PictureHost::Last m_picture;
    Compositor m_compositor;
    std::unique_ptr<IpcPlacementTransport> m_transport;
};

QTEST_MAIN(TestPlacementIpcBridge)
#include "test_placement_ipc_bridge.moc"
