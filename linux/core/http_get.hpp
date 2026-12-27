// SPDX-License-Identifier: GPL-3.0-or-later
// One HTTP/1.0 GET over TCP, as client/vimp.cpp's netHttpGet does it on Windows: 1.5 s to connect, send and read,
// the whole answer (headers included) up to 32 KB. Used by `vimp-linux-helper --http`, because the game on PengVIn
// has no network. The reply the helper prints is "C\n" and the answer when the connection was made, "N\n" when not.
#pragma once

#include "http_transport.hpp"
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string>

namespace vimp_linux {

constexpr size_t kHttpMaxBody = 32768;

inline bool httpGet(const std::string& host, const std::string& port, const std::string& path, std::string* body,
                    int timeoutMs = 1500) {
    if (!http_transport::validTarget(path)) return false;
    http_transport::Connection conn(timeoutMs);
    if (!conn.open(host, port)) return false;
    const std::string req = "GET " + path + " HTTP/1.0\r\nHost: vimp\r\nConnection: close\r\n\r\n";
    if (conn.writeAll(req)) {
        char buf[2048];
        while (body->size() < kHttpMaxBody) {
            const auto n = conn.readSome(buf, std::min(sizeof buf, kHttpMaxBody - body->size()));
            if (n <= 0) break;
            body->append(buf, static_cast<size_t>(n));
        }
    }
    return true; // The existing helper protocol reports connection, not HTTP success.

}

inline std::string encodeHttpReply(bool connected, const std::string& body) { return connected ? "C\n" + body : "N\n"; }

// false: no connection (or a reply that is not ours). body gets what followed "C\n".
inline bool decodeHttpReply(const std::string& out, std::string* body) {
    if (out.size() >= 2 && out[0] == 'C' && out[1] == '\n') {
        body->append(out, 2, std::string::npos);
        return true;
    }
    return false;
}

}  // namespace vimp_linux
