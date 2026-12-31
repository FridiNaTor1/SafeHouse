#pragma once
// System Cracker (Bentley's Hackpack's twin-stick minigame; notes/SYSTEMCRACKER.md): the arcade cabinet's game menu
// (the stage grid: 20 stages + 4 secret blocks from the FrontEnd level's <arcade Name="SystemCracker">), the stage's
// challenges, the stage itself (the game mode / HUD class C8e18f0, the player ship SystemCrackerShip, the drones,
// gunships, firewalls, keys, warps, pickups, the level's goals and director scripts), the results and the save.
#include <cstdint>
#include <array>
#include <functional>
#include <string>
#include <vector>

// the game's types the interface names (XMB nodes, debug readouts: minigame_types.h on the game's include path,
// ape-common/hackpack-engine/game/, Sly4-Release/game/; the sources use its whole engine layer, minigame_host.h)
#include "minigame_types.h"


namespace ape { class Director; }


namespace game {

class GameApp;

namespace sc {

bool Active();                      // the minigame owns the frame (menu or stage)
// from the cabinet (FrontEnd mechanic): the arcade's level SystemCrackerA with the stage grid over it
void EnterFromCabinet(GameApp& app);
// the cabinet's grid in the FrontEnd level chose a stage (game/cabinetgrid.cpp): the LevelWipe, the stage with its
// challenges; leaving goes back to that grid
void EnterStageFromCabinet(GameApp& app, int cell);
// --level SystemCrackerX (developers, the PS3's command-line level): straight into a stage, its challenges skipped
void StartLevel(GameApp& app, const std::string& levelName);
// a mission of another game (Sly 4's hacking, hackpack_guest.h): the level by its registry name straight into play
// with its own goals and scripts, no arcade or challenges; MissionState: 0 playing, 1 won (after the win's freeze
// screen), 2 left (the pause menu's exit, or the level could not load); EndMission unloads it
void StartMission(GameApp& app, const std::string& levelName);
int MissionState();
int MissionScore();   // the part's score (the run's, with a ContinueScoring part's carried score)
void EndMission();
// the stage's players (its LevelParams <Player>s; 1 when none is loaded)
int Players();
// back to the arcade's street at the cabinet (the grid's ○): the stage and its level unloaded (also --leak-loads)
void LeaveToArcade(GameApp& app);
void Update(GameApp& app, float dt, uint32_t pressed, uint32_t held);
void QueueWorldEffects();           // world-space key tether and Laser Loop, once per drawn frame
void Draw();                        // the HUD and the menus (GUI space), after the world
// the director's actions and broadcasts the minigame handles (false: not ours)
bool Action(ape::Director& d, const ape::XmbNode& action);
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

// developers (a host's route pilot, Sly 4's game/pilot.h `sc`): what a player looking at the screen knows, read only:
// the ship, the camera's floor axes (the left stick's frame: right, screen up), the current goal's place (its
// trigger's centre; a keypad on the way: its key, the nearest ship garage first when the ship has no tether, then the
// lock) and what can be shot (drones: a firewall's links too, gunships, giants, mines, generators)
struct PilotView {
    bool playing = false, hasTarget = false;
    float ship[3]{}, right[3]{}, up[3]{}, target[3]{};
    std::vector<std::array<float, 3>> foes;
    // the ship's sphere at its height moved from a to b meets no wall (floors ignored): the pilot's paths
    std::function<bool(const float a[3], const float b[3])> clear;
};
bool Pilot_View(PilotView& out);

} // namespace sc
} // namespace game
