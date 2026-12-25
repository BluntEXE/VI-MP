#pragma once

#include "natives.h"

namespace vimp::gamehost::ped {

// Script-thread observations, not network state. Read exactly the observation
// requested; do not probe all states, cache across frames, or suppress errors.
// Return the SDK's signed predicate value, including non-canonical true values.
enum class State {
    ragdoll, jumping, falling, climbing, vaulting, climbing_ladder,
    swimming, swimming_underwater, ducking, shooting, in_melee, being_grappled,
    entering_vehicle, in_any_vehicle
};
std::int32_t read(EntityRef ped, State state);
std::int32_t in_vehicle(EntityRef ped, EntityRef vehicle);
EntityRef local_ped();
std::int32_t local_player_index();

} // namespace vimp::gamehost::ped
