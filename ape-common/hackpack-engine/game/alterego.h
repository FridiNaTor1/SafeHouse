#pragma once
// Alter Ego (Bentley's Hackpack's side-on shooter; notes/ALTEREGO.md): Bentley's avatar BentleyRambo (AlterEgo_Bentley,
// the player class C8d86a8) flies through a circuit board that scrolls along the stage's camera spline, shooting the
// NanoBot waves, the NanoCannons, the MetaBlob walls and the CPU boss, collecting Ion Bits that fill the POW meter
// and level up its weapons (the ten level components), smart bombs, masks and health. The game mode class C8e1ac8
// (vf5c the start, vf24 the per-frame state machine) runs the camera, the waves and the menus; the cabinet's grid,
// challenges, results and save are the arcade's shared front end (game/arcade.h).
#include <cstdint>
#include <string>

#include "../ape/xmb.h"
#include "debug.h"

namespace ape { class Director; }

namespace game {

class GameApp;

namespace ae {

bool Active();
// from the cabinet (FrontEnd arcade "AlterEgo"): the arcade's level AlterEgoA with the stage grid over it
void EnterFromCabinet(GameApp& app);
void EnterStageFromCabinet(GameApp& app, int cell);   // the cabinet's grid chose a stage: the LevelWipe, its challenges
// --level AlterEgoX (developers): straight into a stage; --level AlterEgoGrid: the cabinet's grid
bool StartLevel(GameApp& app, const std::string& levelName);
// a mission of another game (Sly 4's hacking, hackpack_guest.h): the level by its registry name with the host job's
// goals (minigame_mission.h), no arcade or challenges; MissionState: 0 playing, 1 the part ended (won after the
// freeze screen, or a goal of another part asked for), 2 left (the pause menu's exit, or the level did not load)
void StartMission(GameApp& app, const std::string& levelName);
int MissionState();
int MissionScore();   // the part's score (the run's, with a ContinueScoring part's carried score)
void EndMission();
// the stage's players (its LevelParams <Player>s: 2 in the Multi levels; 1 when none is loaded)
int Players();
// back to the arcade's street at the cabinet (the grid's ○): the stage and its level unloaded (also --leak-loads)
void LeaveToArcade(GameApp& app);
void Update(GameApp& app, float dt, uint32_t pressed, uint32_t held);
void Draw();
bool Action(ape::Director& d, const ape::XmbNode& action);
void AnimFireWeapon(int entity);
bool Broadcast(const std::string& group, const std::string& event, const ape::XmbNode& action);
void Dump(const char* path);   // BENTLEY_AE_DUMP=FILE at exit

// the debug menu (game/debugmenu.cpp, notes/DEBUG.md): the stage's state for the readout (false: not running), the
// stage won now (its challenges as earned: written to the save like a real win; false: no stage being played), health
// back to full
bool Debug_Info(dbg::MinigameInfo& out);
bool Debug_Win();
void Debug_Refill();

} // namespace ae
} // namespace game
