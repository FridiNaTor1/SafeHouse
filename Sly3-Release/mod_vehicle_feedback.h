#pragma once

struct ALO;
struct LO;
struct SW;
struct XP;

namespace sly3
{
struct ModVehicleFeedbackSettings
{
    int maximum = 100;
    float impactThresholdKmh = 12.0f;
    float impactDamagePerKmh = 1.25f;
    float guardImpactThresholdKmh = 16.0f;
    float guardImpactDamagePerKmh = 1.5f;
};

void BeginModVehicleFeedback(const SW* world, ALO* car, const ModVehicleFeedbackSettings& settings);
void EndModVehicleFeedback(const SW* world, const LO* car);
void ObserveModVehicleImpact(ALO* car, const XP& contact, int carSide);
// True when the registered vehicle in this world has reached zero native HP.
bool UpdateModVehicleFeedback(SW* world);
void DrawModVehicleFeedback(SW* world);
}
