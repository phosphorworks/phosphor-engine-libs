// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementIpc/CompositorProcess.h>

#include "parentpid.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIODevice>
#include <QLatin1StringView>
#include <QString>

#include <cstddef>
#include <memory>
#include <string_view>

#include <sys/socket.h>
#include <sys/types.h>
#include <wayland-client-core.h>

namespace PhosphorPlacementIpc {

namespace {

/// The parent of the process, or 0. The kernel shows this file also for a process
/// that it does not let others read, such as KWin with its capability.
qint64 parentOf(qint64 pid)
{
    QFile file(QStringLiteral("/proc/%1/status").arg(pid));
    if (!file.open(QIODevice::ReadOnly)) {
        return 0;
    }
    // The parent is near the top.
    const QByteArray status = file.read(4096);
    return parseParentPidFromStatus(std::string_view(status.constData(), static_cast<std::size_t>(status.size())));
}

/// The file name of its program. Empty for a process that does not let others read.
QString executableOf(qint64 pid)
{
    QString name = QFileInfo(QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(pid))).fileName();
    // The kernel adds this when an update replaced the program of the running process.
    if (name.endsWith(QLatin1StringView(" (deleted)"))) {
        name.chop(10);
    }
    return name;
}

} // namespace

CompositorProcess compositorAt(int socket)
{
    ucred credentials{};
    socklen_t size = sizeof(credentials);
    if (socket < 0 || ::getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0
        || size != sizeof(credentials) || credentials.pid <= 0) {
        return {};
    }
    // The program of the caller is never read: KWin has a capability, so the
    // kernel lets no other process read what it runs. The wrapper has none.
    return {.pid = credentials.pid, .trustsChildren = isKwinWaylandWrapper(executableOf(credentials.pid))};
}

bool isCompositor(const CompositorProcess& compositor, qint64 pid)
{
    // KWin itself starts Xwayland and the input method, so only the wrapper has a
    // child that is the compositor, and no grandchild is one.
    return pid > 0 && compositor.pid > 0
        && (pid == compositor.pid || (compositor.trustsChildren && parentOf(pid) == compositor.pid));
}

bool isKwinWaylandWrapper(QStringView executable)
{
    // A second wrap by Nix adds "_" to the name of the first script, and the
    // program keeps this name.
    return executable == QLatin1StringView("kwin_wayland_wrapper")
        || executable == QLatin1StringView(".kwin_wayland_wrapper-wrapped");
}

CompositorProcess WaylandCompositor::current()
{
    auto* const app = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    auto* const wayland = app ? app->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    wl_display* const display = wayland ? wayland->display() : nullptr;
    const int socket = display ? wl_display_get_fd(display) : -1;
    if (display != m_display || socket != m_socket) {
        m_display = display;
        m_socket = socket;
        m_compositor = compositorAt(socket);
    }
    return m_compositor;
}

std::function<bool(qint64 pid)> waylandCompositorCheck()
{
    return [compositor = std::make_shared<WaylandCompositor>()](qint64 pid) {
        return isCompositor(compositor->current(), pid);
    };
}

} // namespace PhosphorPlacementIpc
