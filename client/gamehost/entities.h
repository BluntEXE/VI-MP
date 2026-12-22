#pragma once

#include "natives.h"

namespace vimp::gamehost {

// Observations run immediately on the game script thread. Submit the reference
// exactly as supplied (even the empty reference); lifetime checks and exception
// boundaries belong to the caller. No cache, snapshot, or implicit existence read.
struct EntityCoordinates { float x, y, z, w; };
std::int32_t entity_exists(EntityRef ref);
EntityCoordinates entity_coordinates(EntityRef ref, std::int32_t alive);
float entity_heading(EntityRef ref);
float entity_speed(EntityRef ref);

} // namespace vimp::gamehost
