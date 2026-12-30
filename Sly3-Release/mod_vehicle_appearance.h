#pragma once

#include <cstddef>
#ifdef SLY_RUNTIME_BEHAVIOR
#include <filesystem>
namespace slyforge::behavior { struct PartLayout; }
#endif
#include <cstdint>
#include <string>
#include <string_view>
#include <glm/mat4x4.hpp>
#include <utility>
#include <vector>

struct ALO;
struct LO;
struct SCENE;
struct SW;

namespace sly3
{
struct ModVehicleSpawnSource;
#ifdef SLY_RUNTIME_BEHAVIOR
bool RegisterGuestVehicle(const std::filesystem::path& home, const std::string& id, bool scripted,
                          const slyforge::behavior::PartLayout* layout = nullptr);
void RemoveGuestVehicle(const std::string& id);
bool ReadGuestVehicle(const std::string& id, ModVehicleSpawnSource& source);
#endif
void LoadModVehicleAppearances(const std::vector<std::string>& roots);
bool StartModVehicleAppearancePlaytest(SW* world, std::string& error);
bool FReadModVehicleSpawnSource(ModVehicleSpawnSource& source, std::string& error, bool addonOnly);
bool FModVehicleAppearanceFits(const ModVehicleSpawnSource& source, LO* vehicle);
// Position and orientation on the fitted chassis, expressed in world units.
bool FModVehicleMountTransform(const ModVehicleSpawnSource& source, LO* vehicle, std::string_view name, glm::mat4& world);
bool FModVehicleDoorMountTransform(const ModVehicleSpawnSource& source, LO* vehicle, std::string_view name,
                                  std::string_view hingeName, glm::mat4& world);
// Request an authored hinge endpoint. Returns the remaining game-clock seconds, or zero if it cannot play.
float PlayVehicleDoor(SW* world, LO* vehicle, std::string_view hingeName, bool open, float gripSeconds = 0.f);

class ModVehicleAppearanceDrawScope
{
public:
    ModVehicleAppearanceDrawScope(SCENE& scene, const std::vector<ALO*>& actors, SW* world);
    ~ModVehicleAppearanceDrawScope();
    ModVehicleAppearanceDrawScope(const ModVehicleAppearanceDrawScope&) = delete;
    ModVehicleAppearanceDrawScope& operator=(const ModVehicleAppearanceDrawScope&) = delete;

private:
    SCENE& m_scene;
    std::size_t m_appended = 0;
    std::vector<std::pair<std::size_t, std::vector<uint8_t>>> m_oldVisibility;
};
}
