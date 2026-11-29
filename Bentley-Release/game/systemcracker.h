#pragma once
// System Cracker (Bentley's Hackpack's twin-stick minigame; notes/SYSTEMCRACKER.md): the arcade cabinet's game menu
// (the stage grid: 20 stages + 4 secret blocks from the FrontEnd level's <arcade Name="SystemCracker">), the stage's
// challenges, the stage itself (the game mode / HUD class C8e18f0, the player ship SystemCrackerShip, the drones,
// gunships, firewalls, keys, warps, pickups, the level's goals and director scripts), the results and the save.
#include <cstdint>
#include <string>

#include "../ape/xmb.h"
#include "debug.h"

namespace game {

class GameApp;
class Director;

namespace sc {

bool Active();                      // the minigame owns the frame (menu or stage)
// from the cabinet (FrontEnd mechanic): the arcade's level SystemCrackerA with the stage grid over it
void EnterFromCabinet(GameApp& app);
// the cabinet's grid in the FrontEnd level chose a stage (game/cabinetgrid.cpp): the LevelWipe, the stage with its
// challenges; leaving goes back to that grid
void EnterStageFromCabinet(GameApp& app, int cell);
// --level SystemCrackerX (developers, the PS3's command-line level): straight into a stage, its challenges skipped
void StartLevel(GameApp& app, const std::string& levelName);
// back to the arcade's street at the cabinet (the grid's ○): the stage and its level unloaded (also --leak-loads)
void LeaveToArcade(GameApp& app);
void Update(GameApp& app, float dt, uint32_t pressed, uint32_t held);
void QueueWorldEffects();           // world-space key tether and Laser Loop, once per drawn frame
void Draw();                        // the HUD and the menus (GUI space), after the world
// the director's actions and broadcasts the minigame handles (false: not ours)
bool Action(Director& d, const ape::XmbNode& action);
bool Broadcast(const std::string& group, const std::string& event, const ape::XmbNode& action, int sender);
// the save's minigame records (save.dat: 12 bytes per game at 0x200 + game * 12; notes/SYSTEMCRACKER.md)
void Save_Load();
// state for the traces / tests (--boot-trace lines "SC_*"; BENTLEY_SC_DUMP=FILE at exit)
void Dump(const char* path);

// the debug menu (game/debugmenu.cpp, notes/DEBUG.md): the stage's state for the readout (false: not running), the
// stage won now (its challenges as earned: written to the save like a real win; false: no stage being played), health
// back to full
bool Debug_Info(dbg::MinigameInfo& out);
bool Debug_Win();
void Debug_Refill();

} // namespace sc
} // namespace game
