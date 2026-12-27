#pragma once
#include <cstddef>
#include <cstdint>

// Per traversal, not a process-wide permission cache. An unavailable query stops the scan rather
// than asking the OS about every subsequent slot under the game lock.
struct RegionSpan {
    uintptr_t lo{}, hi{};
    bool allowed{}, failed{};
    template<class Query> bool contains(uintptr_t a, size_t n, Query query) {
        if (failed || n == 0 || n > UINTPTR_MAX - a) return false;
        const uintptr_t end = a + n;
        while (a < end) {
            if (a < lo || a >= hi) {
                if (!query(a, lo, hi, allowed) || a < lo || a >= hi) {
                    failed = true;
                    return false;
                }
            }
            if (!allowed) return false;
            a = hi;
        }
        return true;
    }
};
