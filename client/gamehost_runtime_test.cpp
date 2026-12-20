// Runtime metadata is queried independently and never promotes unknown builds.
#include "gamehost/runtime.h"

#include <cstdio>

namespace {

unsigned build_calls, version_calls;
std::uint32_t next_build, next_version;
std::uint32_t read_build() { ++build_calls; return next_build; }
std::uint32_t read_version() { ++version_calls; return next_version; }

bool run() {
    using vimp::gamehost::RuntimeInfo;
    const RuntimeInfo absent{};
    if (absent.game_build_stamp() || absent.backend_version()) return false;
    const RuntimeInfo mock{&read_build, &read_version};
    next_build = 1794606036u;
    next_version = 0xfedcba98u;
    if (mock.game_build_stamp() != 1794606036u || build_calls != 1 || version_calls != 0) return false;
    next_build = 0u;
    if (mock.game_build_stamp() != 0u || build_calls != 2 || version_calls != 0) return false;
    next_build = 0xffffffffu;
    if (mock.game_build_stamp() != 0xffffffffu || build_calls != 3 || version_calls != 0) return false;
    if (mock.backend_version() != next_version || build_calls != 3 || version_calls != 1) return false;
    next_version = 0;
    if (mock.backend_version() != 0u || version_calls != 2) return false;
    const RuntimeInfo partial{nullptr, &read_version};
    if (partial.game_build_stamp() != 0u || version_calls != 2) return false;
    return partial.backend_version() == 0u && version_calls == 3 && build_calls == 3;
}

} // namespace

int main() {
    if (!run()) {
        std::fputs("GameHost runtime metadata did not preserve provider values or query counts\n", stderr);
        return 1;
    }
    return 0;
}
