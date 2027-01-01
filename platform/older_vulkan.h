#ifndef CANE_PLATFORM_OLDER_VULKAN_H_
#define CANE_PLATFORM_OLDER_VULKAN_H_
// Vulkan drivers older than the renderer asks for (no dynamic rendering, no descriptor indexing, ...; vk_compat.h
// replaces what is missing): when a game uses one. Such a device went to OpenGL before those replacements existed, and
// where OpenGL runs the game it still does. The replacements are used
//   - when the player chose Vulkan, or the build has no OpenGL for the device,
//   - when OpenGL then cannot run the game: no context, limits too low, a program the driver does not build. That is
//     noted in <user-dir>/vulkan-older.txt, so the next Auto starts go to Vulkan at once (until the game is updated).
// One copy of the rules for the three starts (vk_game.cpp, Sly 2's and Sly 3's renderer.cpp).
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "renderer_choice.h"

namespace cane::renderer::older {

struct State {
    bool automatic = false;   // the choice is Auto
    bool allowed = false;     // this start may use an older driver
    bool possible = false;    // Vulkan was refused for its age, or not tried
    std::string vulkan;       // why Vulkan did not start (cannotRun)
};
inline State& state() {
    static State s;
    return s;
}
inline std::filesystem::path file(const std::filesystem::path& userDirectory) { return userDirectory / "vulkan-older.txt"; }

inline bool remembered(const std::filesystem::path& userDirectory, const std::string& version) {
    const Marker m = readMarker(file(userDirectory));
    return m.present && m.version == markerVersion(version);
}

// Before a start: whether CaneVk::Options::olderDrivers is on for it.
inline bool allow(Choice wanted, bool onlyVulkan, const std::filesystem::path& userDirectory, const std::string& version) {
    State& s = state();
    s.automatic = wanted == Choice::Auto;
    s.allowed = s.allowed || wanted == Choice::Vulkan || onlyVulkan || (s.automatic && remembered(userDirectory, version));
    return s.allowed;
}
// The start marker sends Auto to OpenGL (`skipped`) although that is known not to run the game here: Vulkan again.
inline bool again(bool skipped) {
    if (skipped) std::printf("Renderer: OpenGL could not run the game here: Vulkan on the older driver again\n");
    return skipped;
}
// Vulkan did not start: `aged` its driver is an older one that was not allowed, or Vulkan was not tried at all.
inline void notStarted(bool aged, const std::string& why) { state().possible = aged, state().vulkan = why; }

// Whether an OpenGL that cannot run the game still leaves Vulkan on an older driver (the games then check early that
// their largest program builds).
inline bool possible() { return state().automatic && !state().allowed && state().possible; }

// OpenGL cannot run the game here: true when the start is to be made again, with Vulkan on the older driver. `marker`:
// the start marker, which would send Auto to OpenGL.
inline bool openGlFailed(const std::string& why, const std::filesystem::path& userDirectory, const std::string& version,
                         const std::filesystem::path& marker) {
    if (!possible()) return false;
    state().allowed = true;
    std::printf("Renderer: OpenGL cannot run the game here (%s): Vulkan on the older driver instead\n", why.c_str());
    std::fflush(stdout);
    clearMarker(marker);
    Marker m;
    m.pid = currentProcessId();
    m.version = markerVersion(version);
    m.reason = why.substr(0, why.find('\n'));
    writeMarkerFile(file(userDirectory), m, "OpenGL could not run the game here: Auto uses Vulkan on the older driver, until the game is updated.");
    return true;
}

// Neither Vulkan nor OpenGL runs the game on this device: the line the launcher says it by, in the player's language
// (launcher/backend.h explainedProcess), with both reasons. The caller then ends the game.
inline void cannotRun(std::string openGl) {
    if (openGl.find("glfwInit") != std::string::npos || openGl.find("GLFW") == 0) return;   // (no display: not the graphics chip)
    for (char& c : openGl) if (c == '\n') c = ' ';
    const std::string& vulkan = state().vulkan;
    std::printf("graphics: %s%sOpenGL: %s\n", vulkan.empty() ? "" : ("Vulkan: " + vulkan).c_str(), vulkan.empty() ? "" : "; ", openGl.c_str());
    std::fflush(stdout);
}

}  // namespace cane::renderer::older
#endif  // CANE_PLATFORM_OLDER_VULKAN_H_
