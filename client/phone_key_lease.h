#pragma once
#include <cstdint>

// One synthetic key at a time. A failed UP stays pending; do not emit another DOWN until it succeeds.
struct PhoneKeyLease {
    int held = 0;
    uint64_t until = 0;
    template <class Send> bool release(Send send) {
        if (held && !send(held, 0)) return false;
        held = 0;
        return true;
    }
    template <class Send> bool press(int key, uint64_t now, uint64_t ms, Send send) {
        if (key <= 0 || key >= 256) return false;
        if (key != held) {
            if (!release(send) || !send(key, 1)) return false;
            held = key;
        }
        until = ms > UINT64_MAX - now ? UINT64_MAX : now + ms;
        return true;
    }
    template <class Send> void tick(uint64_t now, Send send) {
        if (held && now >= until) release(send);
    }
};
