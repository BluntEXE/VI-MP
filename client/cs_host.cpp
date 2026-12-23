// vimp-cs.exe: the process the resources' client C# runs in, started and locked up by the game (cs.cpp). It starts the
// .NET runtime, then does what the game asks and asks the game for natives, by turns (cs_link.h).
#include "cs_link.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

using hostfxr_handle = void*;
struct hostfxr_initialize_parameters {
    size_t size;
    const wchar_t* host_path;
    const wchar_t* dotnet_root;
};
using hostfxr_initialize_for_runtime_config_fn = int32_t(__cdecl*)(const wchar_t* runtime_config_path,
                                                                   const hostfxr_initialize_parameters* parameters,
                                                                   hostfxr_handle* host_context_handle);
using hostfxr_get_runtime_delegate_fn = int32_t(__cdecl*)(const hostfxr_handle host_context_handle, int32_t type, void** delegate);
using hostfxr_close_fn = int32_t(__cdecl*)(const hostfxr_handle host_context_handle);
using hostfxr_error_writer_fn = void(__cdecl*)(const wchar_t* message);
using hostfxr_set_error_writer_fn = hostfxr_error_writer_fn(__cdecl*)(hostfxr_error_writer_fn error_writer);
constexpr int32_t hdt_load_assembly_and_get_function_pointer = 5;
using load_assembly_and_get_function_pointer_fn = int(__stdcall*)(const wchar_t* assembly_path, const wchar_t* type_name,
                                                                  const wchar_t* method_name, const wchar_t* delegate_type_name,
                                                                  void* reserved, void** delegate);
const wchar_t* const kUnmanagedCallersOnly = reinterpret_cast<const wchar_t*>(-1);

// Host/Game.cs's side of the calls.
struct Buf {
    const uint8_t* p;
    int32_t n;
};
using InitFn = int(__stdcall*)(void* host, void* put);
using DispatchFn = int(__stdcall*)(const Buf* fields, int32_t count, void* out);

cslink::Line g_line;
DispatchFn g_dispatch = nullptr;

// Without the game there is nothing to do here: the job it holds ends this process with it.
[[noreturn]] void lost() { ExitProcess(3); }

const auto kKeepWaiting = [] { return true; };

cslink::Msg next() {
    cslink::Msg m;
    if (!g_line.wait(kKeepWaiting) || !g_line.take(m, kKeepWaiting)) lost();
    return m;
}

void send(uint32_t kind, const std::vector<std::string>& f) {
    if (!g_line.send(kind, f, kKeepWaiting)) lost();
}

void __stdcall put(void* out, const uint8_t* p, int32_t n) {
    static_cast<std::string*>(out)->assign(reinterpret_cast<const char*>(p), n > 0 ? static_cast<size_t>(n) : 0);
}

void serve(const cslink::Msg& m) {
    std::vector<Buf> b;
    for (const auto& s : m.f) b.push_back({reinterpret_cast<const uint8_t*>(s.data()), static_cast<int32_t>(s.size())});
    std::string out;
    const int rc = g_dispatch(b.data(), static_cast<int32_t>(b.size()), &out);
    if (out.size() > cslink::kMaxMessage / 2) {
        send(cslink::kFail, {"the answer is too big"});
        return;
    }
    send(rc == 0 ? cslink::kReply : cslink::kFail, {std::move(out)});
}

int __stdcall hostCall(const Buf* f, int32_t n, Buf* result) {
    static std::string answer;  // one thread calls the game (Host/Game.cs)
    std::vector<std::string> fields;
    size_t total = 0;
    for (int32_t i = 0; i < n; ++i) {
        fields.emplace_back(reinterpret_cast<const char*>(f[i].p), static_cast<size_t>(f[i].n));
        total += fields.back().size();
    }
    bool ok = total <= cslink::kMaxMessage / 2;
    if (ok) {
        send(cslink::kCall, fields);
        while (true) {
            cslink::Msg m = next();
            if (m.kind == cslink::kCall) {
                serve(m);
                continue;
            }
            ok = m.kind == cslink::kReply;
            answer = cslink::field(m, 0);
            break;
        }
    } else {
        answer = "the call is too big";
    }
    result->p = reinterpret_cast<const uint8_t*>(answer.data());
    result->n = static_cast<int32_t>(answer.size());
    return ok ? 0 : 1;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring g_hostErrors;
void __cdecl hostError(const wchar_t* message) {
    if (g_hostErrors.size() < 4000) g_hostErrors += std::wstring(message) + L" ";
}

// Starts the .NET of `root` with the C# API beside this program. Returns what went wrong.
std::string boot(const std::wstring& fxr, const std::wstring& root) {
    std::wstring dir(32768, L'\0');
    dir.resize(GetModuleFileNameW(nullptr, dir.data(), static_cast<DWORD>(dir.size())));
    dir.resize(dir.find_last_of(L"\\/") + 1);
    HMODULE lib = LoadLibraryExW(fxr.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return "cannot load " + narrow(fxr) + " (error " + std::to_string(GetLastError()) + ")";
    auto get = [lib](const char* name) { return reinterpret_cast<void*>(GetProcAddress(lib, name)); };
    auto init = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(get("hostfxr_initialize_for_runtime_config"));
    auto getDelegate = reinterpret_cast<hostfxr_get_runtime_delegate_fn>(get("hostfxr_get_runtime_delegate"));
    auto close = reinterpret_cast<hostfxr_close_fn>(get("hostfxr_close"));
    auto setErrors = reinterpret_cast<hostfxr_set_error_writer_fn>(get("hostfxr_set_error_writer"));
    if (!init || !getDelegate || !close) return narrow(fxr) + " is too old: install the .NET 10 runtime or newer";
    if (setErrors) setErrors(hostError);
    const std::wstring config = dir + L"CitizenFX.Core.Client.runtimeconfig.json", assembly = dir + L"CitizenFX.Core.Client.dll";
    hostfxr_initialize_parameters params{sizeof(hostfxr_initialize_parameters), nullptr, root.c_str()};
    hostfxr_handle ctx = nullptr;
    const int32_t rc = init(config.c_str(), &params, &ctx);
    if (rc < 0 || !ctx) {
        if (ctx) close(ctx);
        char code[16];
        snprintf(code, sizeof code, "0x%08X", static_cast<unsigned>(rc));
        return std::string("the .NET runtime did not start (") + code + "): " +
               (g_hostErrors.empty() ? "install the .NET 10 runtime or newer (x64)" : narrow(g_hostErrors));
    }
    load_assembly_and_get_function_pointer_fn load = nullptr;
    const int32_t got = getDelegate(ctx, hdt_load_assembly_and_get_function_pointer, reinterpret_cast<void**>(&load));
    close(ctx);
    if (!load) {
        char code[16];
        snprintf(code, sizeof code, "0x%08X", static_cast<unsigned>(got));
        return std::string("the .NET runtime did not start (") + code + "): " + narrow(g_hostErrors);
    }
    InitFn initFn = nullptr;
    const wchar_t* type = L"Vimp.Host.Game, CitizenFX.Core.Client";
    if (load(assembly.c_str(), type, L"Init", kUnmanagedCallersOnly, nullptr, reinterpret_cast<void**>(&initFn)) != 0 || !initFn ||
        load(assembly.c_str(), type, L"Dispatch", kUnmanagedCallersOnly, nullptr, reinterpret_cast<void**>(&g_dispatch)) != 0 || !g_dispatch)
        return "the C# API in " + narrow(assembly) + " does not match this vimp-cs.exe: " + narrow(g_hostErrors);
    if (setErrors) setErrors(nullptr);
    if (initFn(reinterpret_cast<void*>(&hostCall), reinterpret_cast<void*>(&put)) != 0) return "the C# API did not start";
    // .NET runs, and nobody's C# does yet: from here on, no win32k (cs.cpp, isBlind).
    PROCESS_MITIGATION_SYSTEM_CALL_DISABLE_POLICY blind{};
    blind.DisallowWin32kSystemCalls = 1;
    if (!SetProcessMitigationPolicy(ProcessSystemCallDisablePolicy, &blind, sizeof blind))
        return "closing the screen to C# failed (error " + std::to_string(GetLastError()) + ")";
    return {};
}

HANDLE handleArg(const wchar_t* s) { return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(wcstoull(s, nullptr, 10))); }

}

// vimp-cs.exe <shared memory> <the game's event> <this side's event> <hostfxr.dll> <.NET folder>
int wmain(int argc, wchar_t** argv) {
    if (argc != 6) return 2;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);  // a crash ends it at once, with no report to wait for
    g_line.s = static_cast<cslink::Shared*>(MapViewOfFile(handleArg(argv[1]), FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(cslink::Shared)));
    if (!g_line.s) return 2;
    g_line.wake[cslink::kGame] = handleArg(argv[2]);
    g_line.wake[cslink::kHost] = handleArg(argv[3]);
    g_line.me = cslink::kHost;
    const std::string error = boot(argv[4], argv[5]);
    cslink::Msg first = next();
    if (!error.empty()) {
        send(cslink::kFail, {error});
        Sleep(INFINITE);
    }
    serve(first);
    while (true) {
        cslink::Msg m = next();
        if (m.kind == cslink::kCall) serve(m);
    }
}
