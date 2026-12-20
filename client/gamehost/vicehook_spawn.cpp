#include "spawn.h"
#include <main.h>

namespace vimp::gamehost {

SpawnResult spawn_entity(const SpawnRequest& request, EntityRef initial) {
    const auto& p = request.position;
    const Vector3 pos{p.x, p.y, p.z, p.w};
    Entity made{initial.first, initial.second};
    BOOL status = FALSE;
    switch (request.kind) {
    case SpawnKind::object:  status = spawnObject(request.model, pos, &made); break;
    case SpawnKind::ped:     status = spawnPed(request.model, pos, request.heading, &made); break;
    case SpawnKind::vehicle: status = spawnVehicle(request.model, pos, request.heading, &made); break;
    }
    return {status, {made.a, made.b}};
}

} // namespace vimp::gamehost
