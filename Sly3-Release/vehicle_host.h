#pragma once

// Engine-side operations for all registered vehicle packages. Mod projects
// use the public SDK headers and never depend on the game object layout.

#include "mod_vehicle_drive.h"
#include "mod_vehicle_feedback.h"
#include <glm/vec3.hpp>
#include <optional>
#include <string>

struct LO;
struct SW;

namespace sly3
{
enum class ModVehicleWaterBehavior { Stock, Sink, SinkWithDriverDeath };

struct ModVehicleSpawnSource
{
    std::string id;
    std::string world;
    int oid = 0;
    ModVehicleWaterBehavior waterBehavior = ModVehicleWaterBehavior::Stock;
    float waterDepthMetres = 0.5f;
    std::string displayName;
    bool headlightsEnabledAtSpawn = false;
    float headlightsRangeMetres = 0.0f;
    float cameraPitchOffsetDegrees = 18.0f;
    float cameraDistanceScale = 1.10f;
    bool addon = false;
    ModVehicleFeedbackSettings feedback;
    ModVehicleDriveSettings drive;
    float beamIntensity = 0.f;
};

bool StartModVehicleSpawnPlaytest(SW* world, std::string& error);
bool StartModVehicleAddon(SW* world, std::string& error);
void ResetModVehicleBeforeTransition(SW* world);
#ifdef SLY_RUNTIME_BEHAVIOR
bool StartGuestVehicle(SW* world, const std::string& id, bool testWorld, std::string& error);
void StopGuestVehicle(SW* world, const std::string& id);
struct GuestVehicleSnapshot { unsigned flags; float speedKmh; };
GuestVehicleSnapshot GuestVehicleState(SW* world, const std::string& id);
bool RequestGuestVehicle(SW* world, const std::string& id, unsigned op);
// A successful request supplies one simulation step of the owned vehicle.
// Negative throttle selects reverse. Brake has priority. Positive steer is right.
struct GuestDriveControls { float throttle, brake, steer; };
bool RequestGuestDrive(SW* world, const std::string& id, float throttle, float brake, float steer);
void CancelGuestDrive();
void CancelGuestDrive(const std::string& owner);
std::optional<GuestDriveControls> GuestDriveForVehicle(SW* world, const LO* vehicle);
#endif
void UpdateModVehicleSpawnPlaytest(SW* world);
void DrawModVehicleSpawnHint(SW* world);
const ModVehicleSpawnSource* SpawnSourceForVehicle(const SW* world, const LO* vehicle);
LO* PloModVehicleSpawned(const SW* world);
LO* PloModVehicleDriver(const SW* world);
bool FModVehicleDriverActive(const SW* world, const LO* vehicle);
bool FModVehicleParkingBrake(LO* vehicle, LO* other);
bool FModVehicleTouchesCoin(const SW* world, LO* vehicle, const glm::vec3& center, float radius);
bool FModVehicleExitPosition(SW* world, LO* vehicle, glm::vec3& center);
}
