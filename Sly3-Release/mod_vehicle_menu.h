#pragma once

#include <string_view>

struct LO;

#ifdef SLY_RUNTIME_BEHAVIOR
#include "modloader.h"
#endif

namespace sly3
{
#ifdef SLY_RUNTIME_BEHAVIOR
struct GarageOption {
    slyforge::VehicleCard card;
    std::string displayName;
    slyforge::behavior::MenuResult policy{};
    bool custom = false, parked = false;
};
void ApplyGuestMenu(const slyforge::behavior::MenuResult&);
bool ApplyGuestGarage(std::vector<GarageOption> options, std::string_view owner, bool parked, const LO* player);
std::string_view FocusedGuestVehicle();
void DeferGuestMenu(const LO* player);
void CaptureRecoveringDriverInput(const LO* player);
void UpdateStandaloneArenaMenu(const LO* player);
#endif
enum class ModVehicleMenuChoice { None, Spawn, Despawn };

ModVehicleMenuChoice UpdateModVehicleMenu(std::string_view displayName, bool parked, const LO* player);
bool FModVehicleMenuOpen();
void DrawModVehicleMenu();
void ResetModVehicleMenu();
bool FModVehicleDoorPressed();
bool FTakeModVehicleDoorPress(const LO* player);
void DrawModVehicleDoorPrompt(const LO* player, bool driving);
void DrawModVehicleParkingFailure();
}
