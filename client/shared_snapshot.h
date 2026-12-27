#pragma once
#include <atomic>
#include <memory>
#include <utility>

// Publish immutable snapshots across the script and render threads. Use the standard
// shared_ptr atomic operations (also available in C++17/libstdc++11) rather than
// atomic<shared_ptr<T>>, which older Linux toolchains do not implement.
template<class T>
class SharedSnapshot {
    std::shared_ptr<const T> value_;
public:
    SharedSnapshot() = default;
    SharedSnapshot(const SharedSnapshot&) = delete;
    SharedSnapshot& operator=(const SharedSnapshot&) = delete;

    std::shared_ptr<const T> load() const noexcept {
        return std::atomic_load_explicit(&value_, std::memory_order_seq_cst);
    }
    void store(std::shared_ptr<const T> next) noexcept {
        std::atomic_store_explicit(&value_, std::move(next), std::memory_order_seq_cst);
    }
};
