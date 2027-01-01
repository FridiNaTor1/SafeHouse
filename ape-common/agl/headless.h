#pragma once
// The headless test mode (Bentley-Release/notes/ENGINE.md "Headless test mode"), shared by the Sanzaru ports: no window
// system and no GPU. `--headless` or <GAME>_HEADLESS=1 (BENTLEY_HEADLESS, SLY4_HEADLESS: the game's environment prefix)
// runs every path (the game, --level, --bench-load, --bench-havok, --view-level) on GLFW's null
// platform (no display connection at all) and the shared Vulkan renderer on a software driver (Mesa's lavapipe) without
// a surface: the frames go to the renderer's offscreen target, which --shots / --screenshot read back.
//
// Headless_Setup() must run before GLFW or the Vulkan loader start (the top of main): it sets the environment that
// selects them (CANE_GLFW_PLATFORM=null, <GAME>_RENDERER=vulkan, VK_DRIVER_FILES = lavapipe's ICD only, implicit layers
// off, DISPLAY / WAYLAND_DISPLAY removed). Headless_Verify() then proves that no GPU was touched: the process has no
// /dev/dri node open and no hardware driver mapped, and the renderer's device is the software one; otherwise it exits.
#include <string>

namespace ape {

// the game's environment prefix for <prefix>_HEADLESS, <prefix>_HEADLESS_ICD and <prefix>_RENDERER ("BENTLEY" unless set;
// call before the functions below)
void Headless_SetPrefix(const char* prefix);
// --headless on the command line or <prefix>_HEADLESS=1 (Setup also sets <prefix>_HEADLESS=1 so child code sees it)
bool Headless_Requested(int argc, char** argv);
bool Headless();
// the environment before anything loads (false + why when no software Vulkan driver was found)
bool Headless_Setup(std::string* why);
// the software ICD chosen ("" before Setup)
const std::string& Headless_Icd();
// no /dev/dri open, no hardware GL / Vulkan driver mapped, and (when given) the device name is a software one;
// on a failure: the reason on stderr and the process exits with 70 (`when` names the check point in the message)
void Headless_Verify(const char* when, const char* deviceName = nullptr);
// the same checks without exiting (the self-test): "" when clean, else the first problem
std::string Headless_Problem(const char* deviceName = nullptr);

// memory (leak checks): the process's resident set, the C heap in use (glibc's mallinfo2; 0 elsewhere)
size_t Mem_RssBytes();
size_t Mem_HeapBytes();

// a screenshot (RGB rows, top first): PNG when the file ends in .png, else PPM (P6)
bool WriteImage(const std::string& file, int width, int height, const std::string& rgb);

// --headless-selftest (ctest bentley-headless): a window on the null platform, the renderer on lavapipe, a cleared
// frame plus a 2D quad read back and checked, no GPU touched. 0 ok, 1 a failure, 77 no software driver here (skipped)
int Headless_Selftest();

} // namespace ape
