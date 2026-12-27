// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "server_endpoint.h"
#include <arpa/inet.h>
#include <charconv>
#include <cstring>
#include <string>
#include <string_view>

namespace vimp_linux {

// First line from the dedicated relay process. Datagram payloads never reach this
// channel. A missing, invalid, or stale announcement must not grant local access.
class RelayPeer {
public:
    void reset() { seen_ = false; endpoint_.clear(); local_ = false; }
    bool firstLine(std::string_view line) {
        if (seen_) return false;
        seen_ = true;
        constexpr std::string_view prefix = "VIMP_RELAY_PEER/1 ";
        if (line.substr(0, prefix.size()) != prefix) return false;
        auto value = line.substr(prefix.size());
        if (value.empty() || value.size() > 128 || value.find('\0') != std::string_view::npos) return false;

        std::string_view host, port;
        const bool ipv6 = value.front() == '[';
        if (ipv6) {
            const auto close = value.find(']');
            if (close == std::string_view::npos || close + 1 >= value.size() || value[close + 1] != ':') return false;
            host = value.substr(1, close - 1);
            port = value.substr(close + 2);
        } else {
            const auto colon = value.find(':');
            if (colon == std::string_view::npos) return false;
            host = value.substr(0, colon);
            port = value.substr(colon + 1);
        }
        unsigned p = 0;
        if (port.empty()) return false;
        const auto parsed = std::from_chars(port.data(), port.data() + port.size(), p);
        if (parsed.ec != std::errc{} || parsed.ptr != port.data() + port.size() || p == 0 || p > 65535) return false;
        sockaddr_storage addr{};
        int len = 0;
        if (ipv6) {
            sockaddr_in6 a{};
            a.sin6_family = AF_INET6;
            a.sin6_port = htons(static_cast<uint16_t>(p));
            // Interface-scoped link-local peers are not a reliable local-dev
            // identity across the host/game namespace; fail closed for them.
            if (inet_pton(AF_INET6, std::string(host).c_str(), &a.sin6_addr) != 1) return false;
            len = sizeof(a);
            std::memcpy(&addr, &a, sizeof(a));
        } else {
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons(static_cast<uint16_t>(p));
            if (inet_pton(AF_INET, std::string(host).c_str(), &a.sin_addr) != 1) return false;
            len = sizeof(a);
            std::memcpy(&addr, &a, sizeof(a));
        }
        endpoint_ = server_endpoint::numeric(addr, len);
        local_ = !endpoint_.empty() && server_endpoint::loopback(addr, len);
        return !endpoint_.empty();
    }
    const std::string& endpoint() const { return endpoint_; }
    bool loopback() const { return local_; }
private:
    bool seen_ = false, local_ = false;
    std::string endpoint_;
};

}  // namespace vimp_linux
