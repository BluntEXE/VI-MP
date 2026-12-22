#include "vehicle.h"
#include "../host/natives.h"

namespace vimp::gamehost {

float vehicle_engine_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_ENGINE_HEALTH(Vehicle{v.first, v.second});
}

float vehicle_body_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_BODY_HEALTH(Vehicle{v.first, v.second});
}

void unlock_vehicle_doors(EntityRef v) {
    VEHICLE::SET_VEHICLE_DOORS_LOCKED(Vehicle{v.first, v.second}, 1);
}

void set_vehicle_density_this_frame(float normal, float random, float parked) {
    VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(normal);
    VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(random);
    VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(parked);
}

} // namespace vimp::gamehost
