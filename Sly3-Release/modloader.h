#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#ifdef SLY_RUNTIME_BEHAVIOR
#include <nlohmann/json_fwd.hpp>
#include "../tools/SlyForgeSDK/guest/include/sly/garage.h"
#include "../tools/SlyForgeSDK/guest/include/sly/ui.h"
#endif

struct CAMERA;
namespace slyforge {
#ifdef SLY_RUNTIME_BEHAVIOR
struct ArenaCard {
    std::string id, title;
};
struct VehicleCard {
    std::string key;
    behavior::GarageResult profile{}; // Zero layers selects the localized default card.
};
#endif

// Engine-facing gateway. Package contents, WAMR instances, grants and
// diagnostic sessions stay private to the runtime. One loader per game loop.
class ModLoader final {
public:
    ModLoader();
    ~ModLoader();
    ModLoader(const ModLoader&) = delete;
    ModLoader& operator=(const ModLoader&) = delete;

    bool worldReady(int record, bool testWorld);
    void beginSimulation(int frame, unsigned int serial, bool paused);
    void update(float seconds, bool transitioning);
    void unload();
    static std::string_view message();

#ifdef SLY_RUNTIME_BEHAVIOR
    bool preloadSea();
    void applyCamera(CAMERA&) const;
    static void acceptedGadget(uint32_t item);
    static bool uiEnabled();
    static bool uiModal();
    static void sampleUi(const ui::Input& input);
    static void drawUi(void (*draw)(const ui::Canvas&));
    // Owned, ordered snapshot. Safe to keep during draw, never a guest address.
    static std::vector<VehicleCard> vehicleGallery();
    static std::vector<ArenaCard> arenaGallery();
    static bool openArena(std::string_view id, bool watch);
    enum class Argument { Unknown, Accepted, Invalid };
    static Argument parseArgument(int& index, int argc, char** argv);
    static bool configure(bool testWorld, bool isolated, const std::vector<std::string>& packages, bool seaTest);
    static bool privateLibrary();
    static bool staged();
    static void resetOverlay();
    static void stageOverlay(const std::string& id, const std::filesystem::path& content);
    static void discover(const std::string& directory, const char* region,
                         const std::vector<std::string>& packageIds,
                         const std::map<std::string, std::string>& occupiedFiles,
                         const std::filesystem::path& installation = {}, const nlohmann::json* manifest = nullptr);
    // Immutable views into approved packages. Valid until the next discovery.
    static std::map<std::string, const std::vector<uint8_t>*> levelParts(std::string_view index);
#endif
private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace slyforge
