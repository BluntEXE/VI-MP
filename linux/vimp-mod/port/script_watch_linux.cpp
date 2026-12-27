// SPDX-License-Identifier: GPL-3.0-or-later
// The script thread checks its own deadline; no signal handler, suspended thread or
// asynchronous call into Lua. Like the Windows watchdog this cannot preempt a native C call
// or a __gc metamethod. The sandbox must keep debug.sethook unavailable to resources.
#include "script_watch.h"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}
#include <atomic>
#include <chrono>

namespace script_watch {
namespace {
using Clock = std::chrono::steady_clock;
constexpr int kStride = 4096;
std::atomic<uint32_t> limitMs{kLimitMs};
char key;
struct Budget { bool active; int64_t end; uint32_t ms; };
int64_t now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}
Budget* budget(lua_State* L) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &key);
    auto* b = static_cast<Budget*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return b;
}
void check(lua_State* L, lua_Debug*) {
    const Budget* b = budget(L);
    if (b && b->active && now() >= b->end) {
        // Deliver the error again at the next instruction, even after a protected call.
        lua_sethook(L, check, LUA_MASKCOUNT, 1);
        luaL_error(L, "stopped: it ran for more than %d milliseconds", static_cast<int>(b->ms));
    }
    // A coroutine might still have its old expired hook count on the next protected call.
    if (lua_gethookcount(L) != kStride) lua_sethook(L, check, LUA_MASKCOUNT, kStride);
}
}
void open(lua_State* L) {
    if (!budget(L)) {
        auto* b = static_cast<Budget*>(lua_newuserdatauv(L, sizeof(Budget), 0));
        *b = {};
        lua_rawsetp(L, LUA_REGISTRYINDEX, &key);
    }
    // Lua copies the hook to newly created coroutines. All coroutines in one resource
    // share its registry and therefore its deadline, even when they resume on another turn.
    lua_sethook(L, check, LUA_MASKCOUNT, kStride);
}
int call(lua_State* L, int nargs, int nresults) {
    Budget* b = budget(L);
    if (!b) { open(L); b = budget(L); }
    const bool outermost = !b->active;
    if (outermost) {
        b->active = true;
        b->ms = limitMs.load(std::memory_order_relaxed);
        b->end = now() + b->ms;
        lua_sethook(L, check, LUA_MASKCOUNT, kStride);
    }
    const int status = lua_pcall(L, nargs, nresults, 0);
    if (outermost) {
        b->active = false;
        lua_sethook(L, check, LUA_MASKCOUNT, kStride);
    }
    return status;
}
void limit(uint32_t ms) { limitMs.store(ms, std::memory_order_relaxed); }
} // namespace script_watch
