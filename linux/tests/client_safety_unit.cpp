// SPDX-License-Identifier: GPL-3.0-or-later
#undef NDEBUG
#include <cassert>
#include <vector>
#include <thread>
#include "region_span.h"
#include "map_hooks.h"
#include "phone_key_lease.h"
#include "bonepreview.h"
#include "shared_snapshot.h"

int main() {
    struct Snapshot {
        int generation;
        std::vector<int> values;
    };
    SharedSnapshot<Snapshot> published;
    assert(!published.load());
    published.store(std::make_shared<Snapshot>(Snapshot{1, {1, 1, 1}}));
    const auto retained = published.load();
    std::atomic<bool> ready{false}, done{false};
    std::thread reader([&] {
        ready.store(true);
        do {
            auto view = published.load();
            if (view) {
                assert(view->values.size() == 3);
                for (int value : view->values) assert(value == view->generation);
            }
        } while (!done.load());
    });
    while (!ready.load()) std::this_thread::yield();
    for (int i = 2; i < 5000; ++i) {
        published.store(std::make_shared<Snapshot>(Snapshot{i, {i, i, i}}));
        if (i % 11 == 0) published.store(nullptr);
    }
    done.store(true);
    reader.join();
    published.store(nullptr);
    assert(!published.load() && retained->generation == 1 && retained->values[0] == 1);


    PhoneKeyLease lease;
    std::vector<int> events;
    bool refuseUp = false;
    auto emit = [&](int vk, int down) {
        if (refuseUp && !down) return false;
        events.push_back(down ? vk : -vk);
        return true;
    };
    assert(!lease.press(256, 1, 3, emit));
    assert(lease.press(38, 1, 3, emit) && lease.press(38, 2, 4, emit));
    assert(lease.press(40, 3, 6, emit));
    refuseUp = true;
    assert(!lease.press(41, 4, 6, emit));
    lease.tick(9,emit);
    refuseUp = false;
    lease.tick(10,emit);
    assert((events == std::vector<int>{38,-38,40,-40}) && !lease.held);
    assert(lease.press(41,12,1,emit) && lease.release(emit) && lease.release(emit));
    assert((events == std::vector<int>{38,-38,40,-40,41,-41}));

    RegionSpan regions;
    int queries = 0;
    auto query = [&](uintptr_t a, uintptr_t& lo, uintptr_t& hi, bool& ok) {
        ++queries;
        if (a >= 32768u * 2048u) return false;
        lo = a < 4096 ? 0 : 4096;
        hi = a < 4096 ? 4096 : 32768u * 2048u;
        ok = a < 4096;
        return true;
    };
    assert(!regions.contains(UINTPTR_MAX-1, 4, query) && !queries);
    for (uintptr_t i=0;i<32768;++i) assert(regions.contains(i*2048, 0x2ec, query) == (i < 2));
    assert(queries == 2);
    assert(!regions.contains(4095, 2, query)); // crosses into the unbacked range
    assert(!regions.contains(32768u*2048u, 1, query));
    int before = queries;
    assert(!regions.contains(32769u*2048u, 1, query) && queries == before);

    map_hooks::Original slot{};
    int fixture{};
    // Host fixture enters the consumer before returning to the registering thread.
    auto install = [&](uintptr_t* output) {
        std::atomic_ref<uintptr_t>(*output).store(reinterpret_cast<uintptr_t>(&fixture), std::memory_order_release);
        return slot.load(std::memory_order_acquire) == &fixture;
    };
    assert(!slot.load() && install(&slot.value));
    int touched = 0, restored = 0;
    assert(!bonepreview::runBatch(4, [&](int row, bool undo) {
        if (undo) ++restored; else ++touched;
        return row != 1;
    }, [] { assert(false); return false; }));
    assert(touched == 2 && restored == 2);
}
