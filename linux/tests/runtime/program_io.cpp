// SPDX-License-Identifier: GPL-3.0-or-later
// Test the exact helper reader used by masterlist/stream fetch. Fake host descriptors,
// not a process, UDP socket, or real server.
#include "../../vimp-mod/port/relay_net.cpp"
#include <cassert>
#include <thread>
std::thread writer;
int mode;
extern "C" void logLine(const char*) {}
int main() {
    pengvin_programs_api_t api{};
    api.run = [](uintptr_t, const pengvin_program_run_t*, pengvin_program_started_t* s) -> int32_t {
        int output[2]; if (pipe(output)) return 1;
        s->output = output[0]; s->errors = -1;
        writer = std::thread([fd=output[1], test=mode] {
            if(test == 0) { if(write(fd,"hello",5) != 5) std::abort(); }
            if(test == 1) { for(int i=0; i<500; ++i) { if(write(fd,"x",1)<0) break; std::this_thread::sleep_for(std::chrono::milliseconds(2)); } }
            if(test == 2) { char block[4096]{}; for(int i=0; i<300; ++i) if(write(fd,block,sizeof block)<0) break; }
            close(fd);
        });
        return 0;
    };
    relayNetConfigure(api, "helper", "/unused");
    for(mode=0; mode<3; ++mode) {
        std::string out;
        const auto elapsed = std::chrono::steady_clock::now();
        bool good = runProgram("helper", {}, "", mode==1 ? 40 : 1000, &out);
        writer.join();
        if(mode==1) assert(std::chrono::steady_clock::now()-elapsed < std::chrono::milliseconds(500));
        assert(mode==0 ? good && out=="hello" : !good && out.empty());
    }
}
