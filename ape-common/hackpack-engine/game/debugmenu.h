#pragma once
// The PC debug menu (not in the original game), Sly 2's (Sly2-Release/debugmenu.h) for Bentley's Hackpack: the same
// keys, look and pages where they fit (notes/DEBUG.md). The menu itself is shared with Sly 4
// (ape-common/world/debugmenu_core.h); debugmenu.cpp holds the Hackpack's pages. Only with the launcher's Settings >
// Advanced > Debug mode on (`<user-dir>/Debug Mode.ini`, as Sly 1 / 2 / 3; BENTLEY_DEBUG=1 for tests): with it off
// nothing here reads or takes any input, no hook is installed and the game runs exactly as without this file.
//
// The keys, menu closed (platform/debug_freeze.h): F1 the free camera, Shift+F1 the freeze camera (Off / Fixed /
// Follow), F8 freeze time, Shift+F8 faster, Ctrl+F8 slower, F11 the HUD; a short note shows what changed.
// F10, or R1 + Select on a pad, opens it: the game freezes (no update at all) and a translucent panel lists Warps /
// Minigame / Noclip / Progress / Speed / Free Camera / Display / Render / Reset World. D-pad or stick (or the arrow
// keys / W S / the mouse) move, Cross (Enter / Space / left click) selects, Circle / Triangle / Start (Esc / right click)
// go back. Rows that write the save are marked "[save]"; nothing else reaches it.
//
// Test aid: BENTLEY_DEBUG_OPEN="FRAME:ROW,ROW,..." opens the menu at main-loop frame FRAME and selects those rows one
// frame apart (screenshots of the pages: notes/DEBUG.md).

namespace game {

class GameApp;

void DebugMenu_Init();                          // Game_Init, after the app (reads Debug mode; installs the hooks)
bool DebugMenu_On();                            // Debug mode
void DebugMenu_Frame(GameApp& app, float dt);   // Game_RunFrame, before the app's update: the menu, the warps, the tools
bool DebugMenu_WorldPaused();                   // the menu is open or the time is frozen: the app's update is skipped
float DebugMenu_TimeScale();                    // the game's speed (1 = normal)
bool DebugMenu_HudHidden();                     // F11: the GUI and the HUD's 3D pass not drawn
void DebugMenu_Draw();                          // Game_Draw, after the GUI: the panel, the readouts, the notes

}  // namespace game
