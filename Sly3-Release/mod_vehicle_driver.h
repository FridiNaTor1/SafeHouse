#pragma once

#include <glm/vec3.hpp>
#include <glm/vec2.hpp>

struct ALO;
struct LO;
struct SW;

namespace sly3
{
struct ModVehicleSpawnSource;
float BeginModVehicleDoorReach(SW*, const ModVehicleSpawnSource&, LO* vehicle, LO* player);
void StopModVehicleDoorReach(SW*);
bool BeginModVehicleDriver(SW*, const ModVehicleSpawnSource&, LO* vehicle, LO* player);
float ModVehicleDoorLeadIn(const SW*, float openingSeconds);
float BeginModVehicleDriverExit(SW*, const glm::vec3& outsideActorCenter);
void CancelModVehicleDriverExit(SW*);
#ifdef SLY_RUNTIME_BEHAVIOR
void ReleaseModVehicleDriver(SW*, glm::vec3 landing, glm::vec2 travel, glm::vec2 carry);
#endif
bool FModVehicleEntering(const SW*, const LO* vehicle);
void UpdateModVehicleDriver(SW*);
void StopModVehicleDriver(SW*);
// The driver's real actor remains out of the gameplay world while its skin is rendered in the seat.
int NModVehicleDriverDrawOverride(const ALO*);
}
