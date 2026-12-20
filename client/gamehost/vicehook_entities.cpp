#include "entities.h"
#include <natives.h>  // pinned SDK's typed wrappers

namespace vimp::gamehost {
namespace {
Entity sdk_entity(EntityRef ref) { return {ref.first, ref.second}; }
}

std::int32_t entity_exists(EntityRef ref) {
    return ENTITY::DOES_ENTITY_EXIST(sdk_entity(ref));
}
EntityCoordinates entity_coordinates(EntityRef ref, std::int32_t alive) {
    const Vector3 p = ENTITY::GET_ENTITY_COORDS(sdk_entity(ref), alive);
    return {p.x, p.y, p.z, p._w};
}
float entity_heading(EntityRef ref) { return ENTITY::GET_ENTITY_HEADING(sdk_entity(ref)); }
float entity_speed(EntityRef ref) { return ENTITY::GET_ENTITY_SPEED(sdk_entity(ref)); }

} // namespace vimp::gamehost
