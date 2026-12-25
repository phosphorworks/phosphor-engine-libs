// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Listens on the socket of its argument, as a compositor does, and starts a child
// that starts a child. It writes the process IDs of the two on one line, and all
// three end when the standard input closes.

#include <array>
#include <cstdio>
#include <cstring>

#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
void waitForTheEnd()
{
    char byte = 0;
    while (::read(STDIN_FILENO, &byte, 1) > 0) { }
}
} // namespace

int main(int argc, char** argv)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (argc != 2 || std::strlen(argv[1]) >= sizeof(address.sun_path)) {
        return 1;
    }
    std::strcpy(address.sun_path, argv[1]);
    const int server = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    std::array<int, 2> ids{};
    if (server < 0 || ::bind(server, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0
        || ::listen(server, 1) != 0 || ::pipe(ids.data()) != 0) {
        return 1;
    }
    const pid_t child = ::fork();
    if (child == 0) {
        const pid_t grandchild = ::fork();
        if (grandchild != 0) {
            const bool isWritten = ::write(ids[1], &grandchild, sizeof(grandchild)) == sizeof(grandchild);
            waitForTheEnd();
            ::waitpid(grandchild, nullptr, 0);
            ::_exit(isWritten ? 0 : 1);
        }
        waitForTheEnd();
        ::_exit(0);
    }
    pid_t grandchild = 0;
    if (::read(ids[0], &grandchild, sizeof(grandchild)) != sizeof(grandchild)) {
        return 1;
    }
    std::printf("%d %d\n", static_cast<int>(child), static_cast<int>(grandchild));
    std::fflush(stdout);
    waitForTheEnd();
    ::waitpid(child, nullptr, 0);
    return 0;
}
