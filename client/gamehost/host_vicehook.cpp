#include "host.h"

namespace vimp::gamehost {

const HostInfo& host_info() noexcept {
    static constexpr HostInfo compiled{
        kApiMajor, kApiMinor,
        capability_bit(Capability::script_lifecycle) |
        capability_bit(Capability::keyboard_events) |
        capability_bit(Capability::input_blocking) |
        capability_bit(Capability::overlay_drawing) |
        capability_bit(Capability::entity_model),
        "ViceHook"
    };
    return compiled;
}

} // namespace vimp::gamehost
