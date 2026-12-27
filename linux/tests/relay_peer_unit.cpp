// SPDX-License-Identifier: GPL-3.0-or-later
#include "relay_peer.hpp"
#include <cstdio>

int main() {
    int fails = 0;
    auto check = [&](bool value, const char* name) {
        if (!value) { std::fprintf(stderr, "%s\n", name); ++fails; }
    };
    vimp_linux::RelayPeer peer;
    check(peer.endpoint().empty() && !peer.loopback(), "no report: deny local");
    check(peer.firstLine("VIMP_RELAY_PEER/1 127.23.0.1:7788") && peer.loopback(), "actual IPv4 loopback");
    check(!peer.firstLine("VIMP_RELAY_PEER/1 198.51.100.2:7788") && peer.loopback(), "ignore subsequent lines");
    peer.reset();
    check(peer.endpoint().empty() && !peer.loopback(), "reset removes previous peer");
    check(peer.firstLine("VIMP_RELAY_PEER/1 198.51.100.2:7788") && !peer.loopback(), "non-local numeric");
    peer.reset();
    check(!peer.firstLine("VIMP_RELAY_PEER/1 localhost:7788"), "hostname not trusted");
    check(!peer.firstLine("VIMP_RELAY_PEER/1 127.0.0.1:7788") && !peer.loopback(), "invalid first line fails closed");
    peer.reset();
    check(peer.firstLine("VIMP_RELAY_PEER/1 [::1]:7790") && peer.loopback(), "IPv6 loopback");
    peer.reset();
    check(peer.firstLine("VIMP_RELAY_PEER/1 [::ffff:127.0.0.1]:7788") && peer.loopback(), "mapped IPv4 loopback");
    peer.reset();
    check(peer.firstLine("VIMP_RELAY_PEER/1 [2001:db8::2]:7788") && !peer.loopback(), "non-local IPv6");
    for (auto invalid : {"VIMP_RELAY_PEER/1 127.0.0.1:0", "VIMP_RELAY_PEER/1 127.0.0.1:65536",
                         "VIMP_RELAY_PEER/1 127.0.0.1:7788junk", "VIMP_RELAY_PEER/1 [::1]7788",
                         "VIMP_RELAY_PEER/1 127.not-local:7788", "diagnostic line"}) {
        peer.reset();
        check(!peer.firstLine(invalid) && !peer.loopback() && peer.endpoint().empty(), invalid);
    }
    if (!fails) std::puts("relay peer tests passed");
    return fails ? 1 : 0;
}
