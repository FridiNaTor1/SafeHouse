#pragma once

#include <optional>

namespace sly3
{
// A field that is not set inherits the source vehicle's native tuning.
struct ModVehicleDriveSettings
{
    std::optional<float> speedKmh;
    std::optional<float> reverseKmh;
    std::optional<float> steerDegrees;
    std::optional<float> accelerationMps2;
    std::optional<float> brakeMps2;
    // Speed at the door when the rider separates. Missing or zero keeps the ordinary exit.
    std::optional<float> ragdollExitKmh;
};
}
