#pragma once

#include <cstdint>

namespace vimp::gamehost {

// The game build stamp and the host SDK version are independent runtime
// values, not VI:MP's API version or capability bits. Read only the one asked
// for; never cache it and never substitute a known/supported game build.
struct RuntimeInfo {
    using Query = std::uint32_t (*)();
    Query read_game_build_stamp = nullptr;
    Query read_backend_version = nullptr;

    [[nodiscard]] std::uint32_t game_build_stamp() const {
        return read_game_build_stamp ? read_game_build_stamp() : 0;
    }

    [[nodiscard]] std::uint32_t backend_version() const {
        return read_backend_version ? read_backend_version() : 0;
    }
};

// Immutable service provided by the linked client backend.
[[nodiscard]] const RuntimeInfo& runtime_info() noexcept;

} // namespace vimp::gamehost
