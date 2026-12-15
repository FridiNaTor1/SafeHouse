#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct ACTOR;
struct SLY;
#ifndef SLY_LEGACY_GADGETS
#ifdef SLY_RUNTIME_BEHAVIOR
#define SLY_LEGACY_GADGETS 0
#else
#define SLY_LEGACY_GADGETS 1
#endif
#endif
#ifdef SLY_RUNTIME_BEHAVIOR
namespace slyforge::behavior { struct PartLayout; }
#endif

namespace sly3
{
struct MODGADGETSOUND;
struct MODGADGETATTACHMENT;
struct RigidPose;
struct MODGADGETTEXT
{
    std::string name, description;
};

// The package selects its behavior once. Losing a guest callback must never
// change a WASM gadget into a data-only gadget for the remainder of a tick.
enum class GadgetBinding { LegacyData, GuestV1, GuestV2 };

struct MODGADGET : MODGADGETTEXT
{
    GadgetBinding binding = GadgetBinding::LegacyData;
    bool isGuest() const { return binding != GadgetBinding::LegacyData; }
    bool usesGuestActions() const { return binding == GadgetBinding::GuestV2; }
    std::string key;
    float fuelCapacity = 100.0f;
    float fuelPerSecond = 30.0f;
    float fuelRecoveryPerSecond = 26.0f;
    float heatPerSecond = 36.0f;
    float heatRecoveryPerSecond = 45.0f;
    float liftAcceleration = 1200.0f;
    float maxRiseSpeed = 650.0f;
    int startSound = -1, stopSound = -1, overheatSound = -1;
    std::shared_ptr<const MODGADGETSOUND> startClip, stopClip, overheatClip;
    std::shared_ptr<const MODGADGETATTACHMENT> attachment;
    bool showFuelPercent = true;
    bool showHeatMeter = true;
    std::map<std::string, MODGADGETTEXT, std::less<>> localized;
    std::shared_ptr<const RigidPose> pose;
};

inline constexpr int MODGADGET_FIRST = 0x4000;
inline constexpr int MODGADGET_MAX = 12;

#ifdef SLY_RUNTIME_BEHAVIOR
int RegisterGuestGadget(const std::filesystem::path& files, const std::string& key,
                        const slyforge::behavior::PartLayout* layout = nullptr);
void RemoveGuestGadget(int id);
#endif
void ClearGadgetDefinitions();
void LoadGadgetDefinitions(const std::filesystem::path& packageFiles, const std::string& packageId);
const std::vector<MODGADGET>& GadgetDefinitions();
const MODGADGET* FindGadgetDefinition(int id);
int GadgetDefinitionId(const std::string& key);
const MODGADGETTEXT& GadgetText(const MODGADGET& gadget);

struct GadgetMeter
{
    int slot, fuel, heat;
    bool firing, overheated, showFuelPercent, showHeatMeter;
};
bool FGadgetHud(ACTOR* actor, GadgetMeter& hud);
void ApplyGadgetMotion(SLY* sly);
struct GadgetFollow { float lowerCm = -45, upperCm = 130, seconds = .12f; };
bool FGadgetCamera(SLY& sly, GadgetFollow& follow);
}
