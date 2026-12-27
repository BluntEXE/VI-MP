// SPDX-License-Identifier: GPL-3.0-or-later
// What client/vimp.cpp calls that the Linux client does not have yet (client/nui_frame.h and others). Each says so in the log the first time it is used, and answers "nothing there": no shot
// is taken. PARITY.md G9 names what is missing and what replaces it. These are not meant to stay.
// Also absent: the launcher's page over the game (F2 keeps our own menu), the performance readings, the Lua time
// limit, the native console.
#include <windows.h>
#include <main.h>
#include <vhshim.h>

#include "nui.h"
#include "launcherpage.h"
#include "map_categories.h"
#include "map_tooltip.h"
#include "native_blip_names.h"
#include "nui_frame.h"
#include "page_texture.h"
#include "script_watch.h"
#include "sysperf.h"

extern "C" {
#include "lua.h"
}

namespace nuisurf {
bool ensureFrame(std::string&) { return true; }  // PengVIn always has the frame
keyheld::MotionFrame sampleMovement(unsigned) { return {}; }
void start() {}
void ending() {}
bool launcherShown() { return false; }
void setConsoleKeys(int, bool) {}
}  // namespace nuisurf

namespace pagetex {
bool set(int, const Ask&, std::string& why) {
    why = "page textures are not available on Linux yet";
    return false;
}
void setRate(int, uint32_t) {}
void clear(int) {}
void clear() {}
void pause(int, bool) {}
void pause(bool) {}
uint32_t copies(int) { return 0; }
std::string info() { return "page textures are not available on Linux yet"; }
}  // namespace pagetex

namespace nuiframe {
void startProfile(unsigned) {}
void stopProfile() {}
std::string profileJson() { return "{}"; }
std::string gpuDiagnosticCommand(const std::string&) { return "not available on Linux"; }
}  // namespace nuiframe



namespace launcherpage {
bool open(const std::wstring&, const std::string&, int, uint64_t, void (*)(const char*)) { return false; }
void close() {}
State state() { return State::Closed; }
Step step(uint64_t) { return {}; }
void joinFailed(const std::string&) {}
void shutdown() {}
}  // namespace launcherpage

namespace sysperf {
Reading latest() { return {}; }
void stop() {}
}  // namespace sysperf

// No time limit on Lua here: an endless loop in a resource holds the game.
namespace script_watch {
void open(lua_State*) {}
int call(lua_State* L, int nargs, int nresults) { return lua_pcall(L, nargs, nresults, 0); }
}  // namespace script_watch
