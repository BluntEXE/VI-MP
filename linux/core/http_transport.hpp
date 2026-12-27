// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <netdb.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace vimp_linux::http_transport {
using Clock = std::chrono::steady_clock;

inline bool validTarget(const std::string& path) {
    return !path.empty() && path.front() == '/' &&
           std::none_of(path.begin(), path.end(), [](unsigned char c) { return c <= 32 || c == 127; });
}

// One absolute deadline across address attempts, writes and reads. The synchronous system resolver
// cannot be interrupted; returned addresses are used only if the budget has not already expired.
struct Connection {
    Clock::time_point deadline;
    int fd = -1;
    explicit Connection(int timeoutMs) : deadline(Clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs))) {}
    ~Connection() { if (fd >= 0) close(fd); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    bool ready(short events) const {
        for (;;) {
            auto ms = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (ms <= 0) return false;
            pollfd p{fd, events, 0};
            int rc = poll(&p, 1, static_cast<int>(std::min<decltype(ms)>(ms, INT_MAX)));
            if (rc < 0 && errno == EINTR) continue;
            return rc > 0 && (p.revents & (events | POLLHUP | POLLERR)) && !(p.revents & POLLNVAL);
        }
    }
    bool open(const std::string& host, const std::string& port) {
        addrinfo hints{}, *addresses = nullptr;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_flags = AI_NUMERICSERV;
        if (getaddrinfo(host.c_str(), port.c_str(), &hints, &addresses) != 0) return false;
        for (auto* ai = addresses; ai && Clock::now() < deadline; ai = ai->ai_next) {
            fd = socket(ai->ai_family, ai->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC, ai->ai_protocol);
            if (fd < 0) continue;
            if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
            if (errno == EINPROGRESS && ready(POLLOUT)) {
                int err = 0;
                socklen_t len = sizeof err;
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && !err) break;
            }
            close(fd);
            fd = -1;
        }
        freeaddrinfo(addresses);
        return fd >= 0;
    }
    bool writeAll(const std::string& s) const {
        size_t pos = 0;
        while (pos < s.size() && ready(POLLOUT)) {
            const auto n = send(fd, s.data() + pos, s.size() - pos, MSG_NOSIGNAL);
            if (n > 0) pos += static_cast<size_t>(n);
            else if (n == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) break;
        }
        return pos == s.size();
    }
    ssize_t readSome(char* dst, size_t size) const {
        while (ready(POLLIN)) {
            const auto n = recv(fd, dst, size, 0);
            if (n >= 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) return n;
        }
        return -1;
    }
};
} // namespace vimp_linux::http_transport
