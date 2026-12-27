// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>

namespace vimp_linux {
// Syntax only (no resolution). A port on an IPv6 literal always requires brackets.
inline bool parseServerAddress(const std::string& text, std::string& host, uint16_t& port) {
    if (text.empty()) return false;
    for (unsigned char c : text) if (c <= 32 || c == 127) return false;
    std::string name;
    size_t portAt = std::string::npos;
    if (text.front() == '[') {
        const size_t close = text.find(']');
        if (close == std::string::npos) return false;
        name = text.substr(1, close - 1);
        if (close + 1 != text.size()) {
            if (text[close + 1] != ':') return false;
            portAt = close + 2;
        }
    } else {
        const size_t colon = text.find(':');
        if (colon != std::string::npos && colon == text.rfind(':')) {
            name = text.substr(0, colon);
            portAt = colon + 1;
        } else name = text;
    }
    if (name.empty() || name.find_first_of("[]") != std::string::npos) return false;
    unsigned value = 7788;
    if (portAt != std::string::npos) {
        if (portAt == text.size()) return false;
        value = 0;
        for (; portAt < text.size(); ++portAt) {
            const char c = text[portAt];
            if (c < '0' || c > '9') return false;
            value = value * 10 + (c - '0');
            if (value > 65535) return false;
        }
        if (!value) return false;
    }
    host = name;
    port = static_cast<uint16_t>(value);
    return true;
}
} // namespace vimp_linux
