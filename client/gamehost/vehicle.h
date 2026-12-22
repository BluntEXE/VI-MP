#pragma once

#include "natives.h"

namespace vimp::gamehost {

// Game-thread operations. Callers retain all authority, eligibility and timing checks.
float vehicle_engine_health(EntityRef vehicle);
float vehicle_body_health(EntityRef vehicle);
void unlock_vehicle_doors(EntityRef vehicle);
// Apply only for the current frame, in the game's normal/random/parked order.
void set_vehicle_density_this_frame(float normal, float random, float parked);

} // namespace vimp::gamehost
