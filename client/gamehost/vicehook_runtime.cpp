#include "runtime.h"
#include <main.h>  // ViceHook public plugin SDK

namespace vimp::gamehost {
namespace {

// Keep the table constant-initialized. An imported function address may require
// runtime initialization on Windows, so use two local forwarding functions.
std::uint32_t game_build_stamp() { return ::getGameVersion(); }
std::uint32_t backend_version() { return ::getHookVersion(); }
constexpr RuntimeInfo kRuntime{&game_build_stamp, &backend_version};

} // namespace

const RuntimeInfo& runtime_info() noexcept {
    return kRuntime;
}

} // namespace vimp::gamehost
