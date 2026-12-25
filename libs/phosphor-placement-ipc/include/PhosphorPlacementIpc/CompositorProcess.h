// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementipchost_export.h"

#include <QStringView>
#include <QtTypes>

#include <functional>

namespace PhosphorPlacementIpc {

/// The process that serves a Wayland socket.
struct CompositorProcess
{
    /// 0 without one. No process is the compositor then.
    qint64 pid = 0;
    /// A direct child of `pid` is the compositor too. It is so for
    /// kwin_wayland_wrapper, which holds the socket of Plasma and runs KWin.
    bool trustsChildren = false;
};

/// The process at the other end of the connected socket, from the kernel.
[[nodiscard]] PHOSPHORPLACEMENTIPCHOST_EXPORT CompositorProcess compositorAt(int socket);

[[nodiscard]] PHOSPHORPLACEMENTIPCHOST_EXPORT bool isCompositor(const CompositorProcess& compositor, qint64 pid);

/// Whether `executable`, a file name, is the wrapper of KWin. It has two names,
/// because Nix moves the program behind a script.
[[nodiscard]] PHOSPHORPLACEMENTIPCHOST_EXPORT bool isKwinWaylandWrapper(QStringView executable);

/// The compositor of the Wayland connection that Qt has. It reads the process again
/// when Qt connects again, so keep one object.
class PHOSPHORPLACEMENTIPCHOST_EXPORT WaylandCompositor
{
public:
    [[nodiscard]] CompositorProcess current();

private:
    CompositorProcess m_compositor;
    const void* m_display = nullptr;
    int m_socket = -1;
};

/// HostOptions::isCompositor for a program with a Wayland connection.
[[nodiscard]] PHOSPHORPLACEMENTIPCHOST_EXPORT std::function<bool(qint64 pid)> waylandCompositorCheck();

} // namespace PhosphorPlacementIpc
