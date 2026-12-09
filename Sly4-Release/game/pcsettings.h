#pragma once
// The PC settings (notes/PROGRESS.md): <user-dir>/Settings.ini in the Hackpack's schema
// (platform/sly4_settings.h), the Hackpack's display code (ape-common/hackpack-engine/game/display.*: the window mode on
// the chosen monitor, VSync, the frame-rate cap, the aspect ratio, the renderer's internal resolution / MSAA / FSR /
// edge smoothing / LOD 0) and its More Settings page (game/qol.*), which Sly 4 shares: reachable from the Options page
// on the main menu and in the pause menu. The game's own options stay in sly4-options.ini (game/options.h).
#include <array>
#include <string>
#include <utility>
#include <vector>

#include "../../ape-common/display.h"   // (ape::display::Size)
#include "../../ape-common/mouse_input.h"

struct GLFWwindow;

namespace cane::sly4 {
class GameApp;
}

namespace cane::sly4::pc {

// the file, read at start before the window opens (the renderer is chosen then)
void Load();
int Renderer();                   // [Graphics] Renderer for agl::OpenWindow (0 Auto, 1 Vulkan, 2 OpenGL)
std::string Language();           // [Language] Language ("" the system's)
std::string OutputDevice();       // [Audio] Output Device ("" the system default)
const std::array<int, 16>& GamepadBindings();   // the PS3 buttons' pad buttons (PadBindingBits' order)
// a key the shared schema does not know (kept by the INI layer: the motion input's [Spark Runner] keys, game/motion.h);
// null when absent
const std::string* Kept(const char* section, const char* key);

// the window open: the window mode, the swap interval and the renderer's options (nothing for a hidden window but the
// renderer's options)
void Apply(GLFWwindow* window, bool hidden);
// after a presented frame: the frame-rate cap
void Pace();
// the picture inside the framebuffer ([Display] Aspect Ratio; the whole framebuffer for Match Screen)
ape::display::Size Picture(int framebufferWidth, int framebufferHeight);

// the aspect the 3D HUD is placed for on a picture of this aspect ([Display] HUD Placement)
float HudAspect(float pictureAspect);

// the More Settings page's services (qol::Host) for this game
void Install(GameApp& app);
// the GUI's mouse (gui::GuiHost::mouse: the menus' hover / click): sampled once a frame, in the picture's GUI space
void SampleMouse(GLFWwindow* window);
ape::MouseState (*GuiMouse())();
bool MoreOpen();
// the texts' column (game/qol.h Text) for the game's language
int TextColumn();

// the string tables Sly 4 has (GUI/Strings_<name>.str): the setting -> the table's name ("English" for the others)
std::string StringTable(const std::string& setting);
// a string table's language index in the original (FUN_0046e8bc's DAT_010c5a48: the row of its language table at
// 0xae6f1c, which names GUI/Strings_<name>.str): English 0, French 1, SpanishLtm 4, PortugueseBr 17; the movies'
// dialogue track (FUN_0048e710)
int RetailLanguage(const std::string& table);

}  // namespace cane::sly4::pc
