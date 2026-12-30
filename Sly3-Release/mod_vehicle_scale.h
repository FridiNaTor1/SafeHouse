#pragma once

#include <array>
#include <string>
#include <glm/vec3.hpp>

struct LO;

namespace sly3
{
struct ModVehicleSpawnSource;

// Positions in the native chassis frame, in centimetres.
struct ModVehicleSpawnSize
{
    glm::vec3 bodyMin{0.0f}, bodyMax{0.0f};
    std::array<glm::vec3, 4> wheelCenters{};
    std::array<float, 4> wheelRadii{};
    float groundClearance = 0.0f;
    // Optional authored walking lane beside the door, in chassis coordinates.
    bool reserveDoor = false;
    glm::vec3 driverApproach{0.f}, driverEntry{0.f};
};

bool FReadModVehicleAuthoredSize(const ModVehicleSpawnSource& source, ModVehicleSpawnSize& size);
bool FApplyModVehicleAuthoredSize(const ModVehicleSpawnSource& source, LO* clone,
                                 ModVehicleSpawnSize& size, std::string& error);
}
