// The list of mod items scripts fitted on a vehicle (NODE_VEH_MODS; VehMods in proto/src/lib.rs), without the game:
// see vehmods_test.cpp and modsync.h.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace vehmods {
constexpr size_t kMax = 49;  // MAX_VEH_MODS: what fits in kMaxData bytes

// One slot of a vehicle. item 0: a script emptied it. slot 0: an item this game does not know, kept for the others.
struct Entry {
    uint32_t slot = 0, item = 0;
    bool operator==(const Entry& o) const { return slot == o.slot && item == o.item; }
};
using List = std::vector<Entry>;

inline const Entry* find(const List& list, uint32_t slot) {
    for (const Entry& e : list)
        if (slot && e.slot == slot) return &e;
    return nullptr;
}

// The slot's one entry becomes e, last in the list.
inline void put(List& list, Entry e) {
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Entry& x) { return x.slot ? x.slot == e.slot : x.item == e.item; }), list.end());
    list.push_back(e);
}

inline List over(List base, const List& changes) {
    for (const Entry& e : changes) put(base, e);
    return base;
}

inline bool same(const List& a, const List& b) {
    return a.size() == b.size() && std::is_permutation(a.begin(), a.end(), b.begin());
}

inline std::vector<uint8_t> encode(const List& list) {
    std::vector<uint8_t> d{0};
    const auto add = [&](uint32_t x) {
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(x >> (8 * i)));
    };
    for (const Entry& e : list)
        if (!e.item) { add(e.slot); ++d[0]; }
    for (const Entry& e : list)
        if (e.item) add(e.item);
    return d;
}

// slotOf: the slot of an item, 0 unknown. false: not a list a peer sends.
template <typename SlotOf>
bool decode(const std::vector<uint8_t>& d, List& out, SlotOf slotOf) {
    out.clear();
    if (d.empty() || (d.size() - 1) % 4 || d.size() > 1 + 4 * kMax || size_t(d[0]) * 4 > d.size() - 1) return false;
    const size_t n = (d.size() - 1) / 4;
    for (size_t k = 0; k < n; ++k) {
        uint32_t x = 0;
        for (int i = 0; i < 4; ++i) x |= static_cast<uint32_t>(d[1 + 4 * k + i]) << (8 * i);
        if (!x) return false;
        put(out, k < d[0] ? Entry{x, 0} : Entry{slotOf(x), x});
    }
    return true;
}
}  // namespace vehmods
