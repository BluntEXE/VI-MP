// SPDX-License-Identifier: GPL-3.0-or-later
// client/frame_capture.h on Linux: the queue, the frame and the JPEG are in src/shot.rs.
#include "frame_capture.h"

#include <cstddef>

extern "C" {
uint32_t vimp_shot_ask(uint32_t width, float quality, const char* error);
void vimp_shot_cancel(uint32_t id);
bool vimp_shot_take(void (*got)(void*, uint32_t, const char*, size_t, const char*, size_t), void* user);
}

namespace capture {
uint32_t request(uint32_t width, float quality, std::string error) { return vimp_shot_ask(width, quality, error.c_str()); }
void cancel(uint32_t id) { vimp_shot_cancel(id); }
std::vector<Result> takeResults() {
    std::vector<Result> out;
    const auto got = [](void* user, uint32_t id, const char* data, size_t n, const char* error, size_t en) {
        static_cast<std::vector<Result>*>(user)->push_back({id, std::string(data, n), std::string(error, en)});
    };
    while (vimp_shot_take(got, &out)) {}
    return out;
}
// Only the Windows draw path asks these.
bool pending() { return false; }
void submit(ID3D12Device*, ID3D12CommandQueue*, ID3D12Resource*, uint32_t) {}
bool beforeResize(uint32_t) { return true; }
}  // namespace capture
