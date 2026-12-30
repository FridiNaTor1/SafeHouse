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
    bool hardImpactsOnly = false;  // Ignore soft targets and suspension loads for chassis damage.
    bool pushGuards = false;      // Non-damaging, ordinary patrols only.
};

void BeginModVehicleFeedback(const SW* world, ALO* car, const ModVehicleFeedbackSettings& settings);
void EndModVehicleFeedback(const SW* world, const LO* car);
bool FModVehicleDeflectsPatrol(const ALO* car, const LO* other);
void ObserveModVehicleImpact(ALO* car, const XP& contact, int carSide);
// True when the registered vehicle in this world has reached zero native HP.
bool UpdateModVehicleFeedback(SW* world);
void DrawModVehicleFeedback(SW* world);
}
