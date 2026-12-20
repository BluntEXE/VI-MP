#include "lifecycle.h"
#include <main.h>  // ViceHook public plugin SDK

namespace vimp::gamehost {
namespace {

void add_script(void* module, ScriptEntry entry) {
    ::scriptRegister(static_cast<HMODULE>(module), entry);
}

void remove_scripts(void* module) {
    ::scriptUnregister(static_cast<HMODULE>(module));
}

// Constant initialization is important here: the client uses this table in
// DllMain and may unregister during process teardown.
constexpr ScriptLifecycle kScripts{&add_script, &remove_scripts};

}  // namespace

const ScriptLifecycle& script_lifecycle() noexcept {
    return kScripts;
}

void yield_script(std::uint32_t milliseconds) noexcept {
    ::scriptWait(milliseconds);
}

}  // namespace vimp::gamehost
