#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace slyforge { struct Atmosphere; }
namespace slyforge::library {
struct Requirement {
    std::string id, version;
    bool calls{};
};
struct LevelPart {
    int record{}, group{};
    std::string index, fnv64, path;
    std::vector<uint8_t> bytes;
    std::string edition{}; // Empty for the original, single-disc layout.

    std::string packagePath() const {
        return edition.empty() ? "files/" + path : "files/Regional/" + edition + "/" + path;
    }
};
struct WorldAtmosphere {
    std::string edition;
    int record{};
    std::shared_ptr<const Atmosphere> profile;

    std::string packagePath() const {
        return "files/Regional/" + edition + "/levels/" + std::to_string(record) + "/atmosphere.json";
    }
};
struct Package {
    std::string id, kind, key, version, contractDigest, digest;
    // Optional Test World binding for byte replacements at existing private IDs.
    // Never used for grants, replay, normal play or code-only reload.
    std::string privateReloadContract;
    std::vector<Requirement> dependencies;
    std::vector<uint8_t> module;
    std::vector<std::string> files;
    std::vector<LevelPart> levelParts;
    std::filesystem::path content;
    std::vector<std::shared_ptr<void>> locks;
    bool extended{}, panel{}, menu{}, worldRead{}, provides{}, playerRead{}, entityRead{}, gadgetRead{};
    bool cameraRead{}, cameraWrite{};
    bool uiDraw{}, uiInput{}, independentUi{}, seaLaunch{};
    uint32_t commandRights{};
    std::filesystem::path userStorage;
    std::vector<std::pair<std::string,double>> settings;
    std::vector<std::pair<std::string,std::vector<uint8_t>>> assetFiles;
    // Approved startup media never occupies a live guest asset handle.
    std::vector<uint8_t> loadingMovie;
    std::vector<WorldAtmosphere> atmospheres;
    std::string manifestName{}; // Display metadata only. Never an identifier or a path.
};
inline std::filesystem::path testRoot;
inline std::string testProject;
inline std::vector<Package> enabled;
// Explicit isolated replay only. Read and verify the alternative builds
// during discovery, never from a guest or during simulation.
struct ScheduledCode {
    int frame{};
    std::filesystem::path root;
    std::vector<uint8_t> module;
};
inline std::vector<ScheduledCode> replay;
// A standalone test may use only the overlay resolved for this exact stage and edition.
inline std::filesystem::path requestedOverlay, stagedContent;
inline std::string stagedId;
}
