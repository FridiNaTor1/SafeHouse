#pragma once
// A hacking mission's part in one minigame level (Sly 4: notes/PROGRESS.md). The host game's job runs its
// goals across levels: a run of goals whose AssociatedLevel is a minigame level is a mission (hackpack_guest.h), one
// part per level in the run's order ("Alter Ego06" -> "Alter Ego06x" -> ...). While a part plays, the minigame reads
// its goals from here instead of the level's own Goals.xml, and ends the part (won / left) or asks for a goal of
// another part (the scripts' CompleteTo, h_f7635e87: AlterEgo's TeleportToGoal_Common). Without a mission (the
// Hackpack's own stages) Part() is null and nothing here is used.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "minigame_types.h"

namespace game::mission {

struct Part {
    std::string level;                 // the minigame level's registry name ("Alter Ego06x")
    std::vector<ape::XmbNode> goals;   // the job's GoalSets of this part, in order
    size_t first = 0;                  // the goal the part starts at (a jump into the middle of it)
};

const Part* Current();                 // the part being played (null: not a mission)
void SetCurrent(const Part* part);
// the scripts ask for the job's goal with this name hash (CompleteTo): the minigame activates it when it is one of the
// part's goals (index into Part::goals), else ends the part and the guest finds the goal's own part
int GoalIndex(uint32_t goalHash);      // -1: not in this part
void RequestJump(uint32_t goalHash);
bool TakeJump(uint32_t* goalHash);     // the request since the last call (the guest reads it after the part ended)
// the minigames report each goal of the part they activate (Part::goals[index]); the guest shows the job's objective
// ticker for it (the goal's Text, h_cbba30ad), as the host job does for its own goals
void SetGoalHook(std::function<void(const ape::XmbNode& goal)> hook);
void GoalActivated(size_t index);
// the job's checkpoint (Sly 4's GameApp keeps the last activated goal with a checkPoint, 002e4040; our host job:
// GameApp::GoalActivated): the part's goal index, -1 while none of this part's goals has been one
int CheckpointGoal();

// a part's MissionState(): 0 playing, 1 ended (won / its goals done), 2 left, kLost the player lost: Sly 4's
// mechanics ask GameApp for its level state 5 there (System Cracker FUN_003e1020 with the ship's health at 0 outside
// the arcade; Spark Runner FUN_003e7d78 with the ball's lifetime in "destroy"), the death: the picture greys, the
// DeathWipe covers it, the level is loaded again at the job's checkpoint (RPCS3 sc01die: layer-1 states 5 ->
// 6 -> 1 -> 2, a new controllable); the guest does that (hackpack_guest.h)
constexpr int kLost = 3;
constexpr int kRestartCheckpoint = 4;
constexpr int kReturnToTitle = 5;
// true while the guest starts a part again at the checkpoint after a loss (the same mission goes on: test aids that
// count across the attempts keep their counts)
bool Reloading();
void SetReloading(bool on);
// Sly 4's arcade levels (LevelParams DoScoring set and ContinueScoring clear: the level flags' bits 21 / 20, parsed by
// FUN_00481aa8 into +0x15c4): the mechanic's state 5, the ScoreMenu board over the blurred level, holds the play until
// X (Alter Ego FUN_003f4198, System Cracker FUN_003dee58's caller, Spark Runner FUN_003e6058's). The guest shows it;
// while BoardHold() the minigames stay in their start state (Alter Ego before AlterEgoBegin, System Cracker before
// the ship's play, Spark Runner before the countdown)
bool BoardHold();
void SetBoardHold(bool on);
// the run's score (the mechanics' DAT_010bb84c): a ContinueScoring part (System Cracker08b..d) starts with the score
// the previous part ended with; the minigames read CarriedScore() at the part's start (0 for any other part)
int CarriedScore();
void SetCarriedScore(int score);

}  // namespace game::mission
