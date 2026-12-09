#pragma once
// The PC debug menu (not in the original game): Sly 2's and the Hackpack's, shared through
// ape-common/world/debugmenu_core.{h,cpp}, with Sly 4's pages (notes/DEBUG.md). Only with the launcher's Settings >
// Advanced > Debug mode on (`<user-dir>/Debug Mode.ini`; SLY4_DEBUG=1 / 0 overrides it for tests): with it off nothing
// here reads or takes any input and the game runs exactly as without this file.
//
// Keys, menu closed: F1 the free camera, Shift+F1 the freeze camera (Off / Fixed / Follow), F8 freeze time, Shift+F8
// faster, Ctrl+F8 slower, F11 the HUD. F10, or R1 + Select on a pad, opens it: the game freezes and the panel lists
// Warps / Characters / Cheats / Noclip / Progress / Speed / Free Camera / Display / Render / Reset World.
//
// Test aids: SLY4_DEBUG_OPEN="FRAME:ROW,ROW,..." (the menu opens at frame FRAME and selects those rows one frame apart),
// SLY4_DEBUG_WARP="FRAME:TARGET,..." (TARGET a registry path "Japan/Village", "title", "spawnN" (the level's spawn point
// N), "char:ACTOR", "skip", "complete" or "job:LEVELPATH@JOBID"), SLY4_DEBUG_CHEATS="invincible,noclip,items,upgrades,
// costumes,episodes,coins,perf,readout,hud,freecam,follow,fixed,frozen,speed=2[@FRAME]".
#include "pad_state.h"

namespace cane::sly4 {

class GameApp;

void DebugMenu_Init(GameApp& app);         // GameApp::Init (reads Debug mode)
void DebugMenu_Shutdown();                 // GameApp::Shutdown
bool DebugMenu_On();
bool DebugMenu_Open();                     // (the menu is up: the local split screen's menu owner, game/localcoop.h)
void DebugMenu_FilterInput(ape::PadState& pad);   // GameApp::Update, first: the menu's / free camera's input taken
void DebugMenu_Frame(float dt);            // then the menu, the warps, the tools
bool DebugMenu_WorldPaused();              // the menu open or the time frozen: the game's update is skipped
float DebugMenu_TimeScale();               // the game's speed (1 normal)
bool DebugMenu_HudHidden();                // F11: the GUI and the HUD's 3D pass not drawn
void DebugMenu_Draw();                     // GameApp::Draw after the GUI (the 2D pass open)

}  // namespace cane::sly4
