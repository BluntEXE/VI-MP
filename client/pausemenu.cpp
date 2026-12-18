// pausemenu.cpp: the two hooks (pausemenu.h). They do what modsdk's game/gta6/mods_menu_hooks.cpp does (MIT, Copyright
// (c) 2026 The modsdk authors, commit f969a7de; third_party/modsdk/LICENSE), written again for VI:MP: our pages
// instead of its mods, the first bytes checked before hooking, and modsdk's own loader left alone.
#include "pausemenu.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

#include "MinHook.h"

namespace pausemenu {

namespace {

constexpr uint32_t kBuild = 1794606036u;  // game_scarlett_master.exe 1.0.2.1

// docs/ENGINE-ADDRESSES.md, "Pause menu".
constexpr uintptr_t kReadDocument = 0x9DF920;  // void (ctx, out, const u8* data, i32 size, const char* ext, x)
constexpr uintptr_t kUiEvent = 0x1B96760;      // u8 (manager, u32 channel, const u32* payload)
constexpr uint8_t kReadDocumentBytes[] = {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x38, 0x01, 0x00, 0x00,
                                          0x41, 0x81, 0x38, 0x50, 0x53, 0x49, 0x4E};
constexpr uint8_t kUiEventBytes[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                     0x48, 0x81, 0xEC, 0x78, 0x01, 0x00, 0x00};

using ReadDocumentFn = void(__fastcall*)(void* context, void* out, const uint8_t* data, int size, const char* ext,
                                         void* x);
using UiEventFn = uint8_t(__fastcall*)(void* manager, uint32_t channel, const uint32_t* payload);

ReadDocumentFn g_readDocument = nullptr;
UiEventFn g_uiEvent = nullptr;
LogFn g_log = nullptr;
Hooks g_hooks;
std::atomic<bool> g_on{false};

std::mutex g_lock;
std::vector<pm::Page> g_pages;  // the ones the game shows (the last built)
std::vector<uint8_t> g_built[2];  // the game reads the last one while we may build the next
int g_which = 0;
std::atomic<int> g_builds{0}, g_events{0};
std::atomic<bool> g_modsdkSaid{false};

void say(const char* fmt, ...) {
    if (!g_log) return;
    char line[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    g_log(line);
}

bool contains(const uint8_t* data, size_t size, std::string_view text) {
    return std::string_view(reinterpret_cast<const char*>(data), size).find(text) != std::string_view::npos;
}

// The pause menu's layout, by what only it holds (pm::build checks the rest).
bool isPauseMenu(const uint8_t* data, int size) {
    if (data == nullptr || size < 8 || size > (4 << 20) || std::memcmp(data, "RBF0", 4) != 0) return false;
    auto n = static_cast<size_t>(size);
    return contains(data, n, "SCRN_PauseMenu") && contains(data, n, "PREFAB_List_Item_Settings") &&
           contains(data, n, "SS_SaveGame_Index_Open");
}

// modsdk's loader came in after us: it hooks these same functions, so we stand aside (its Mods entry stays).
bool modsdkHere() {
    if (!GetModuleHandleW(L"modsdk.dll")) return false;
    if (!g_modsdkSaid.exchange(true)) say("pause menu: modsdk.dll is in the game: no VI:MP entry, its Mods entry stays");
    return true;
}

// Builds the layout with our entry; false leaves the game's own. Never throws.
bool buildMenu(const uint8_t* data, int size, const uint8_t*& outData, int& outSize) {
    try {
        std::vector<pm::Page> pages = g_hooks.pages ? g_hooks.pages() : std::vector<pm::Page>{};
        std::lock_guard<std::mutex> hold(g_lock);
        int next = g_which ^ 1;
        std::string error;
        if (!pm::build(data, static_cast<size_t>(size), pages, g_built[next], &error)) {
            say("pause menu: no VI:MP entry this time: %s", error.c_str());
            return false;
        }
        g_which = next;
        g_pages = std::move(pages);
        outData = g_built[next].data();
        outSize = static_cast<int>(g_built[next].size());
        int n = ++g_builds;
        if (n <= 3 || n % 50 == 0)
            say("pause menu: VI:MP entry built (%zu pages, %d bytes for the game's %d; %d so far)", g_pages.size(),
                outSize, size, n);
        return true;
    } catch (...) {
        say("pause menu: building the VI:MP entry failed: the game's own menu this time");
        return false;
    }
}

void __fastcall readDocument(void* context, void* out, const uint8_t* data, int size, const char* ext, void* x) {
    if (isPauseMenu(data, size) && !modsdkHere()) {
        const uint8_t* built = nullptr;
        int builtSize = 0;
        if (buildMenu(data, size, built, builtSize)) return g_readDocument(context, out, built, builtSize, ext, x);
    }
    g_readDocument(context, out, data, size, ext, x);
}

uint8_t __fastcall uiEvent(void* manager, uint32_t channel, const uint32_t* payload) {
    if (payload != nullptr && channel == pm::kChannel) {
        pm::Event event;
        {
            std::lock_guard<std::mutex> hold(g_lock);
            event = pm::decode(channel, payload, g_pages);
        }
        if (event.kind != pm::Event::Kind::None) {
            int n = ++g_events;
            if (n <= 5 || n % 50 == 0)
                say("pause menu: %s on page %zu, entry %zu (%d so far)",
                    event.kind == pm::Event::Kind::Select ? "select" : "step", event.page, event.entry, n);
            try {
                if (g_hooks.event) g_hooks.event(event);
            } catch (...) {
            }
            return 1;  // ours: the game never sees it
        }
    }
    return g_uiEvent(manager, channel, payload);
}

bool bytesAre(const uint8_t* at, const uint8_t* want, size_t n) {
    __try {
        return std::memcmp(at, want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool hook(uint8_t* base, uintptr_t rva, const uint8_t* bytes, size_t n, void* detour, void** original,
          const char* what) {
    uint8_t* target = base + rva;
    if (!bytesAre(target, bytes, n)) {
        say("pause menu: off: %s (game+0x%llX) is not what build 1.0.2.1 has there (another mod may hook it)", what,
            static_cast<unsigned long long>(rva));
        return false;
    }
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) {
        say("pause menu: off: cannot hook %s: %s", what, MH_StatusToString(s));
        MH_RemoveHook(target);
        return false;
    }
    return true;
}

}  // namespace

bool start(uintptr_t gameBase, uint32_t build, LogFn log, Hooks hooks) {
    g_log = log;
    if (build != kBuild) {
        say("pause menu: off: this game build (%u) is not 1.0.2.1", build);
        return false;
    }
    if (GetModuleHandleW(L"modsdk.dll")) {
        g_modsdkSaid = true;
        say("pause menu: off: modsdk.dll is in the game and hooks the pause menu itself (its Mods entry stays)");
        return false;
    }
    g_hooks = std::move(hooks);
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) {
        say("pause menu: off: %s", MH_StatusToString(s));
        return false;
    }
    auto* base = reinterpret_cast<uint8_t*>(gameBase);
    // The event hook first: an entry the game shows must have its events taken.
    if (!hook(base, kUiEvent, kUiEventBytes, sizeof kUiEventBytes, reinterpret_cast<void*>(uiEvent),
              reinterpret_cast<void**>(&g_uiEvent), "the interface event post"))
        return false;
    if (!hook(base, kReadDocument, kReadDocumentBytes, sizeof kReadDocumentBytes, reinterpret_cast<void*>(readDocument),
              reinterpret_cast<void**>(&g_readDocument), "the in-memory document reader")) {
        MH_DisableHook(base + kUiEvent);
        MH_RemoveHook(base + kUiEvent);
        return false;
    }
    g_on = true;
    say("pause menu: on: Escape shows a VI:MP entry after Settings");
    return true;
}

bool on() { return g_on; }

void stop() {
    if (!g_on.exchange(false)) return;
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
}

}  // namespace pausemenu
