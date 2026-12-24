#pragma once
// Sly 3 mods with their own program code (package format 3), handled by the launcher itself: what a package contains is
// read by the same code that checks it in the game (Sly3-Release/runtime/library_reader.h), so the player reviews what
// the game will enforce. A package only runs with a local approval of its exact files (<Mods>/.slyforge/grants/<id>.json).
// Every function throws std::runtime_error with an English reason.

#include <filesystem>
#include <map>
#include <memory>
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
    std::vector<std::pair<std::string, std::string>> needs;   // id, version rule
    bool runsHere = false;     // on the region asked for
    bool replaces = false;     // a different build of an installed package
    std::filesystem::path staged;   // empty for an installed package
    std::vector<char> cover;
};

struct State {
    bool approved = false;   // its files and permissions are the approved ones
    bool runs = false;       // and nothing it needs is missing in this region
};

// Whether this build of the game runs such mods. Without it the functions below throw.
bool supported();
// Unpacks an archive outside the packages folder and checks it.
std::shared_ptr<Review> reviewArchive(const std::filesystem::path& archive, const std::filesystem::path& mods, const std::string& region);
std::shared_ptr<Review> reviewInstalled(const std::filesystem::path& mods, const std::string& id, const std::string& region);
// Installs a reviewed archive, and approves the package if nothing changed since the review.
void approve(const std::filesystem::path& mods, Review& review);
void disable(const std::filesystem::path& mods, const std::string& id);
std::map<std::string, State> list(const std::filesystem::path& mods, const std::string& region);

}  // namespace cane::ui::modguest
