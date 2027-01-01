#pragma once
// Spark Runner (Bentley's Hackpack's tilt-the-board marble minigame; notes/SPARKRUNNER.md): the arcade cabinet's game
// menu (the shared arcade front end, game/arcade.h: 20 stages + 4 "?" blocks of the FrontEnd level's <arcade
// Name="SparkRunner">), the stage's challenges, the stage itself (the game mode C8e1a08: vf24 0x2d4de0 the state
// machine, FUN_002d45b8 the tilt; the ball C8d8320: vf14 0x11d9e0, vf178 the contacts, vfac the pickups), the results
// and the save. The tilt comes from the gyro, the mouse or the stick through the original's accelerometer path
// (game/tilt.h).
#include <cstdint>
#include <string>

#include "../ape/xmb.h"
#include "debug.h"

namespace ape { class Director; }

namespace game {

class GameApp;

namespace sr {

bool Active();                      // the minigame owns the frame (menu or stage)
void SetTiltMode(const std::string& mode);
void EnterFromCabinet(GameApp& app);   // the cabinet's ×: SparkRunnerA with the stage grid over it
void EnterStageFromCabinet(GameApp& app, int cell);   // the cabinet's grid chose a stage: the LevelWipe, its challenges
// --level SparkRunnerX (developers): straight into a stage; SparkRunnerGrid: the grid. False: not ours
bool StartLevel(GameApp& app, const std::string& levelName);
// a mission of another game (Sly 4's hacking, hackpack_guest.h): the level by its registry name with the host job's
// goals (minigame_mission.h), no arcade or challenges; MissionState: 0 playing, 1 won (after the win's cutscene), 2 left
void StartMission(GameApp& app, const std::string& levelName);
int MissionState();
int MissionScore();   // the part's score (the run's, with a ContinueScoring part's carried score)
void EndMission();
// back to the arcade's street at the cabinet (the grid's ○): the stage and its level unloaded (also --leak-loads)
void LeaveToArcade(GameApp& app);
void Update(GameApp& app, float dt, uint32_t pressed, uint32_t held);
void QueueTrail();
void Draw();                        // the HUD and the menus (GUI space), after the world
bool Action(ape::Director& d, const ape::XmbNode& action);
bool Broadcast(const std::string& group, const std::string& event, const ape::XmbNode& action);
void Dump(const char* path);        // BENTLEY_SR_DUMP=FILE at exit

// the debug menu (game/debugmenu.cpp, notes/DEBUG.md): the stage's state for the readout (false: not running), the
// stage won now (its challenges as earned: written to the save like a real win; false: no stage being played), health
// back to full
bool Debug_Info(dbg::MinigameInfo& out);
bool Debug_Win();
void Debug_Refill();

} // namespace sr
} // namespace game
