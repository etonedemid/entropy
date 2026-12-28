// Author: etonedemid
// Unix sockets: connect, say, listen, each no longer than its deadline and no more than its limit.
#pragma once
#include "error.hpp"
#include "owned.hpp"
#include <array>
#include <cstring>
#include <poll.h>
#include <span>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>

namespace entropy {

inline Result<Fd> connect_unix(const std::string &path, const Deadline &deadline) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::span room(address.sun_path);
    if (path.empty() || path.size() >= room.size()) return fail("no socket can have this name: " + path);
    std::ranges::copy(path, room.begin());
    Fd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!fd) return failed(errno, "cannot make a socket for", path);
    while (::connect(fd.get(), reinterpret_cast<const sockaddr *>(&address), sizeof address)) {
        // A server whose queue is full says EAGAIN, and there is nothing to wait on.
        if (errno != EAGAIN && errno != EINTR) return failed(errno, "cannot connect to", path);
        if (deadline.over()) return fail("nobody took the call at " + path);
        timespec moment{0, 1'000'000};
        ::nanosleep(&moment, nullptr);
    }
    return fd;
}

// False when the deadline came first.
inline bool ready(const Fd &fd, short what, const Deadline &deadline) {
    pollfd ends{fd.get(), what, 0};
    int n;
    do n = ::poll(&ends, 1, deadline.left()); while (n < 0 && errno == EINTR);
    return n > 0;
}

inline Result<> say(const Fd &fd, std::string_view text, const Deadline &deadline) {
    while (!text.empty()) {
        ssize_t n = ::send(fd.get(), text.data(), text.size(), MSG_NOSIGNAL);
        if (n >= 0) { text.remove_prefix(static_cast<std::size_t>(n)); continue; }
        if (errno == EINTR) continue;
        if (errno != EAGAIN) return failed(errno, "cannot send");
        if (!ready(fd, POLLOUT, deadline)) return fail("the other side does not listen");
    }
    return {};
}

// Everything until the other side closes, or until END has come where END is not 0.
inline Result<std::string> listen_to(const Fd &fd, const Deadline &deadline, char end = 0, std::size_t limit = 1U << 20U) {
    std::string out;
    std::array<char, 1U << 14U> buffer;
    for (;;) {
        ssize_t n = ::recv(fd.get(), buffer.data(), buffer.size(), 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) {
            if (!ready(fd, POLLIN, deadline)) return fail("no answer in time");
            continue;
        }
        if (n < 0) return failed(errno, "cannot hear the answer");
        if (n == 0) return out;
        out.append(buffer.data(), static_cast<std::size_t>(n));
        if (out.size() > limit) return fail("the answer is longer than it may be");
        if (end && out.back() == end) return out;
    }
}

}
