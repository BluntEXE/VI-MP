#pragma once
#include <atomic>
#include <memory>
#include <utility>

// Publish immutable snapshots across the script and render threads. Use the standard
// specialization on modern toolchains, with the equivalent shared_ptr atomic
// operations available in C++17/libstdc++11 as the fallback.
template<class T>
class SharedSnapshot {
#if defined(__cpp_lib_atomic_shared_ptr) && __cpp_lib_atomic_shared_ptr >= 201711L
    std::atomic<std::shared_ptr<const T>> value_{};
#else
    std::shared_ptr<const T> value_;
#endif
public:
    SharedSnapshot() = default;
    SharedSnapshot(const SharedSnapshot&) = delete;
    SharedSnapshot& operator=(const SharedSnapshot&) = delete;

    std::shared_ptr<const T> load() const noexcept {
#if defined(__cpp_lib_atomic_shared_ptr) && __cpp_lib_atomic_shared_ptr >= 201711L
        return value_.load(std::memory_order_seq_cst);
#else
        return std::atomic_load_explicit(&value_, std::memory_order_seq_cst);
#endif
    }
    void store(std::shared_ptr<const T> next) noexcept {
#if defined(__cpp_lib_atomic_shared_ptr) && __cpp_lib_atomic_shared_ptr >= 201711L
        value_.store(std::move(next), std::memory_order_seq_cst);
#else
        std::atomic_store_explicit(&value_, std::move(next), std::memory_order_seq_cst);
#endif
    }
};
