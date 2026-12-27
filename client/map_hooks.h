#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

namespace map_hooks {
#ifdef _WIN32
using Original = std::atomic<void*>;
#else
// Same storage for the host's publish-before-entry operation and every callback load.
// Use a real uintptr_t slot; the layout of std::atomic<void*> is not a C FFI contract.
struct Original {
    alignas(std::atomic_ref<uintptr_t>::required_alignment) uintptr_t value{};
    static_assert(std::atomic_ref<uintptr_t>::is_always_lock_free);
    void* load(std::memory_order order = std::memory_order_seq_cst) noexcept {
        return reinterpret_cast<void*>(std::atomic_ref<uintptr_t>(value).load(order));
    }
    void store(void* p) noexcept {
        std::atomic_ref<uintptr_t>(value).store(reinterpret_cast<uintptr_t>(p), std::memory_order_release);
    }
};
#endif
// Install once from the script thread. The handler and its atomic must live for the process.
// nullptr means success. On a post-install warning the original is still published and callable.
const char* redirect(uintptr_t image, uint32_t build, uintptr_t callRva, uintptr_t expectedTargetRva,
                     void* handler, Original& original) noexcept;

// Only the audited, position-independent map prologues. Pass raw bytes with an explicit length.
const char* detour(uintptr_t image, uint32_t build, uintptr_t rva, std::string_view verifiedPrefix,
                   void* handler, Original& original) noexcept;

// Calls fn on every game script thread before it runs, where the host offers it; false where it does not.
bool observeScripts(void (*fn)()) noexcept;

// Hooks one whole function at image + rva (the game build is checked by the caller). Linux only: nullptr on success.
const char* hookFunction(uintptr_t image, uintptr_t rva, std::string_view expected, void* handler,
                         Original& original) noexcept;
}  // namespace map_hooks
