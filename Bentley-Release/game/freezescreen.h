#pragma once
// The freeze screen (a director's h_661993c7 action: C8d5a80 reads it, its vf0c makes a C8e20e0 (FUN_00301da8) that
// asks GameApp for it (FUN_00356b70: GameApp state 8)). The minigames' wins use it: System Cracker's
// WinSystemCracker and Alter Ego's AlterEgoWin show "HACK COMPLETE" with FreezeScreenType="HackComplete".
//   - the HUD named by FreezeScreenType (Entities.xmb <hud><h_91e9e41a Name="HackComplete" h_2911aa63=
//     "STATIC_JobComplete">: the green swirl backdrop and the text bar) comes in with its <Name>_Intro clip
//     (HackComplete_Intro), "message" in both its texts (3DText_MsgPre / 3DText_MsgPost: FUN_00289da0 slots 0 / 1),
//     "message2" in the next two;
//   - the freeze lasts while that HUD plays its intro (FUN_003579e8: GameApp leaves state 8 when the HUD's state is no
//     longer 1), then GameApp goes back to the game (FUN_00335ac0); the director's sequence holding the action waits
//     for it (WinSystemCracker's SyncSequence Freeze_Seq);
//   - its <FreezeEntity Name> entities keep running while the rest of the game holds (the ship's win flight, Bentley's
//     Victory): the minigame asks FreezeScreen_Runs(name); they are drawn over the backdrop (RPCS3 scN_win3: the ship
//     in front of the swirl), in the HUD's pass.
// Bentley-Release/notes/GUI.md "The freeze screen".
#include <string>
#include <vector>

#include "../ape/xmb.h"

namespace game {

// starts the freeze screen of the action; returns its length (the HUD intro's), 0 if the level has no such HUD
float FreezeScreen_Start(const ape::XmbNode& action);
bool FreezeScreen_Active();
// the action's FreezeEntity names (they keep running during the freeze)
bool FreezeScreen_Runs(const std::string& entityName);
const std::vector<std::string>& FreezeScreen_Entities();
// once a frame (after the HUDs): ends the freeze when its HUD's intro is over
void FreezeScreen_Update(float dt);
// a level change: nothing frozen
void FreezeScreen_Clear();
// how often a freeze screen ended (the minigames' "after the freeze" steps)
int FreezeScreen_Ended();

} // namespace game
