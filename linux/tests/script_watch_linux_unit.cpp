// SPDX-License-Identifier: GPL-3.0-or-later
// Link the shipped watchdog with the repository's CfxLua; no game required.
#include "script_watch.h"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <cstdio>
#include <string_view>
int main() {
    auto *L = luaL_newstate();
    if (!L) return 1;
    luaL_openlibs(L);
    script_watch::open(L);
    script_watch::limit(30);
    auto run = [&](const char* code, bool ok, std::string_view match) {
        if (luaL_loadstring(L, code) != LUA_OK) return false;
        const int status = script_watch::call(L, 0, 1);
        const char* msg = lua_tostring(L, -1);
        const bool good = (status == LUA_OK) == ok && msg && std::string_view(msg).find(match) != std::string_view::npos;
        if (!good) std::fprintf(stderr, "watchdog: unexpected status %d, output %s\n", status, msg ? msg : "(nil)");
        lua_settop(L, 0);
        return good;
    };
    bool ok = run("while true do end", false, "stopped:");
    ok &= run("while true do pcall(function() while true do end end) end", false, "stopped:");
    ok &= run("local ok,e=coroutine.resume(coroutine.create(function() while true do end end)); return tostring(ok)..e", true, "stopped:");
    ok &= run("coroutine.wrap(function() while true do end end)()", false, "stopped:");
    ok &= run("co=coroutine.wrap(function() coroutine.yield(4); return 5 end); return co()", true, "4");
    ok &= run("return co()", true, "5");
    ok &= run("return 'healthy after timeout'", true, "healthy after timeout");
    lua_close(L);
    return ok ? 0 : 1;
}
