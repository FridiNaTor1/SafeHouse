#pragma once
// Sly 3 mods with their own program code (package format 3), handled by the launcher itself: what a package contains is
// read by the same code that checks it in the game (Sly3-Release/runtime/library_reader.h), so the player reviews what
// the game will enforce. A package only runs with a local approval of its exact files (<Mods>/.slyforge/grants/<id>.json).
// Every function throws std::runtime_error with an English reason.

#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cane::ui::modguest {

struct Review {
    Review() = default;
    Review(const Review&) = delete;
    Review& operator=(const Review&) = delete;
    ~Review();   // (an unpacked archive that was not installed is removed)

    std::string id, name, version, author, description, digest;
    std::vector<std::string> permissions, regions, levels;
    std::map<std::string, std::vector<std::string>> atmospheres;  // records per supported edition
    std::vector<std::pair<std::string, std::string>> needs;   // id, version rule
    bool runsHere = false;     // on the region asked for
    bool standalone = false;    // a separate session, never mounted into a normal campaign
    bool replaces = false;     // a different build of an installed package
    std::string replacedDigest;   // exact installed bytes at review time, also for disabled mods
    std::filesystem::path staged;   // empty for an installed package
    std::vector<char> cover;
};

struct State {
    bool approved = false;   // its files and permissions are the approved ones
    bool runs = false;       // and nothing it needs is missing in this region
    bool sea = false;        // standalone launch, only when approved and ready
    std::string digest;      // also available when disabled or on another disc
    std::vector<std::string> dependencies; // granted on any disc, for removal
    bool standalone = false, levelParts = false; // installation requirements even before approval
    bool shaderEngine = false;  // the checked module contains usable embedded shader profiles
};

// Whether this build of the game runs such mods. Without it the functions below throw.
bool supported();
struct NotShader : std::runtime_error {
    NotShader() : std::runtime_error("Expected a Shader Engine package.") {}
};
// Unpacks an archive outside the packages folder and checks it.
std::shared_ptr<Review> reviewArchive(const std::filesystem::path& archive, const std::filesystem::path& mods,
                                      const std::string& region, bool shaderOnly = false);
std::shared_ptr<Review> reviewInstalled(const std::filesystem::path& mods, const std::string& id, const std::string& region);
// Installs a reviewed archive, and approves the package if nothing changed since the review.
void approve(const std::filesystem::path& mods, Review& review);
void disable(const std::filesystem::path& mods, const std::string& id);
// True if the package was detached but cleanup has to wait for a file lock.
bool retire(const std::filesystem::path& mods, const std::string& id, const std::string& digest);
std::map<std::string, State> list(const std::filesystem::path& mods, const std::string& region);

}  // namespace cane::ui::modguest
