// SPDX-License-Identifier: GPL-3.0-or-later
#include "voice.h"
#include "voice_linux.hpp"
#include <chrono>
#include <cstdio>
#include <thread>
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
uint64_t GetTickCount64() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }
int main() {
    std::atomic<int> calls{}, closes{};
    struct Calls { std::atomic<int>& calls; std::atomic<int>& closes; } state{calls, closes};
    pengvin_audio_api_t a{};
    a.ctx = reinterpret_cast<uintptr_t>(&state);
    a.stream_open = [](uintptr_t c, uint32_t, uint16_t, float) -> uint32_t { ++reinterpret_cast<Calls*>(c)->calls; return 1; };
    a.stream_queued = [](uintptr_t c, uint32_t) -> size_t { ++reinterpret_cast<Calls*>(c)->calls; return 0; };
    a.stream_write = [](uintptr_t c, uint32_t, const float*, size_t n) -> size_t { ++reinterpret_cast<Calls*>(c)->calls; return n; };
    a.stream_close = [](uintptr_t c, uint32_t) { ++reinterpret_cast<Calls*>(c)->closes; };
    voice::voiceLinuxConfigure(a, true);
    voice::Core core;
    for (int i=0; i<3; ++i) {
        core.setListenOnly(i == 2);
        core.micState = -2;
        if (!voice::startDevices(core, [](const char* s) { std::puts(s); })) return 1;
        auto until = Clock::now()+1s;
        while (core.micState == -2 && Clock::now()<until) std::this_thread::sleep_for(1ms);
        const bool expected = core.micState == (i == 2 ? 0 : 1);
        std::this_thread::sleep_for(30ms);
        auto before = Clock::now();
        voice::stopDevices();
        if (!expected || Clock::now()-before > 500ms || closes != i+1) return 2;
        const int was = calls;
        voice::restartDevices(); // cannot revive a stopped or unloaded Core.
        std::this_thread::sleep_for(30ms);
        if (calls != was) return 3;
    }
}
