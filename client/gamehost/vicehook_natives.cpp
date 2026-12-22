#include "natives.h"
#include <main.h>  // ViceHook SDK: nativeInit/nativePush64/nativeCall

namespace vimp::gamehost {

bool has_native(NativeId id) { return nativeExists(id.value) != FALSE; }

GameNatives game_natives() {
    return {[](EntityRef entity) -> std::uint64_t {
        // GET_ENTITY_MODEL: the generated SDK wrapper returns a 32-bit Hash.
        // Use the documented cell interface to preserve VI:MP's 64-bit result.
        nativeInit(0x6DEF2C9A2589560Cull);
        nativePush64(entity.first);
        nativePush64(entity.second);
        const auto* result = nativeCall();
        return result ? result[0] : 0;
    }};
}

} // namespace vimp::gamehost
