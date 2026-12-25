#pragma once

#include "natives.h"

namespace vimp::gamehost {

// Game-thread operations. Callers retain all authority, eligibility and timing checks.
float vehicle_engine_health(EntityRef vehicle);
float vehicle_body_health(EntityRef vehicle);
void unlock_vehicle_doors(EntityRef vehicle);
// The litres its tank holds and the litres in it. Both stay as they are, or become 0, for one with no tank.
void vehicle_petrol(EntityRef vehicle, float& capacity, float& level);
// 0 (empty) to 1 (full).
void set_vehicle_petrol(EntityRef vehicle, float fraction);
// Apply only for the current frame, in the game's normal/random/parked order.
void set_vehicle_density_this_frame(float normal, float random, float parked);

} // namespace vimp::gamehost
