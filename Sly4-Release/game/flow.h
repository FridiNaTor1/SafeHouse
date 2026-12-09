#pragma once
// Between the jobs: where the game goes when a job is done, an episode completes, the player returns to the
// hideout or leaves it, as the original's episode manager (DAT_00f64c20) does it:
//  - FUN_0048ec64 -> FUN_002e5414 (a job done): the job complete, its upgrades on sale, the episode's next unlock group
//    (game/progress.h CompleteJob); the next level is the job's h_c9f8b7b3, else the episode's h_c9f8b7b3 (its hideout;
//    the Prologue's is Japan Hideout, the Epilogue's the front end). When the episode is complete (its state 2) the
//    episode's end runs instead (FUN_002e15bc -> FUN_00488d88: GameApp state 3, the outro movie), then the next story
//    episode starts (FUN_002e142c: its LevelHideout).
//  - the pause menu's Return to Hideout (FUN_00476c90 "Safehouse"): the episode's LevelHideout (FUN_007875b4).
//  - the hideout's character select (game/hideout.h) -> the episode's hub (LevelParams DestLevel), as that character.
#include <string>
#include <vector>

namespace cane::sly4 {

class GameApp;

namespace progress { struct EpisodeInfo; struct JobInfo; }

namespace flow {

// the registry path of a level by its name ("Japan Hideout" -> "Japan/Hideout"; "" unknown)
std::string LevelPath(const std::string& levelName);
// the episode a job belongs to; no job: the save's current episode (null: none)
const progress::EpisodeInfo* EpisodeOf(const std::string& job);
// the episode's hideout level (registry path; "" none)
std::string HideoutPath(const std::string& job);

// where the game goes after a job (the original's rules above); the movies on the way (the job's, the episode's outro,
// the next episode's intro) in order
struct Next {
    std::string level;                   // registry path ("" the front end)
    std::string episodeDone;             // the episode the job completed ("" not complete)
    std::string nextEpisode;             // the story episode that opens next
    std::vector<std::string> movies;     // installed movie paths (MOVIES/...)
};
Next AfterJob(const std::string& job);

// the pause menu's Return to Hideout (the job abandoned) and a hideout's exit into the hub as a character
void GoToHideout(GameApp& app, const std::string& job);
// the episode whose LevelHideout is that level ("Japan Hideout"; null: not a hideout), and the hub's hideout
// teleporter's way in: that hideout with no job (false: not a hideout level)
const progress::EpisodeInfo* EpisodeOfHideout(const std::string& levelName);
bool EnterHideout(GameApp& app, const std::string& levelName);

}  // namespace flow
}  // namespace cane::sly4
