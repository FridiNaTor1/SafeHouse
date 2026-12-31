#pragma once

#include "world/goals.h"
// A level's game (M3-M5): the job that runs in it (Scripts/Levels/<Episode>/Jobs/Episode*.xmb <Job iD>: its
// goals and director scripts), Sly 4's director actions, the player (game/player.h), and the streamed clips the level
// needs (game/streaming.h). GameApp makes one with the LevelSession when a level with a job loads (New Game ->
// Paris/Streets runs Paris_Prologue; --level PATH --job ID --goal NAME). See notes/PROGRESS.md.
#include "pad_state.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace hp { struct Cooked; }
namespace ape { class Director; class XmbNode; }

namespace cane::sly4 {

class Assets;
class GameApp;
class LevelSession;

// the job a new game runs in a level (the episode whose <Level Name> is the level's; Paris/Streets: Paris_Prologue)
std::string DefaultJob(const Assets& archive, const std::string& registryPath);

class Job {
public:
    Job(GameApp& app, std::string job, std::string goal);
    ~Job();
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;

    // LevelSession's hooks (set before the level loads)
    // streamed: the groups AddActors streamed in already (not read twice)
    void Prepare(hp::Cooked& cooked, const std::vector<std::string>& streamed = {});
    bool Action(ape::Director& d, const ape::XmbNode& a);
    int AdoptPlacedProp(const std::string& instance);
    // an AnimEvent the level does not run itself (El Jefe's RSendEvent / RFireProjectile)
    void AnimEvent(int entity, const ape::XmbNode& event);
    // after the level loaded, before its control script starts (Sly 4's actions in StartLevel)
    void Attach(LevelSession& level);
    // then the job's documents, goals and player, then the first (or the chosen) goal
    struct CinematicResume {
        world::Goals::ReloadState goals;
        std::string checkpoint;
    };
    void Start(LevelSession& level, const CinematicResume* resume = nullptr);
    // one frame: the goals, the directors and the world (the level's Update), the player and its camera
    void Update(float dt, const ape::PadState& pad);
    // a director's message box (msg, ContinueMsg): the Prompt HUD over the held game until Cross
    void MessageBox(const std::string& msg, const std::string& continueMsg);
    // a box with a Yes / No row (FUN_00489a80's callbacks): Cross runs yes, Circle closes it
    void AskBox(const std::string& msg, const std::string& buttons, std::function<void()> yes, std::function<void()> no = {});
    void DrawSearchlights();
    // over the GUI: the cinematic bars and the screen fade (the 2D pass is open)
    void DrawOverlay(int width, int height);
    // the save waits (GameApp::RequestAutosave): a cinematic plays or the player has no control yet (the original
    // writes a requested autosave once the cutscene is over: the PS3 save of a new game holds "autosave warning", the
    // goal after the intro's IGC)
    bool SaveBlocked() const;
    // the game's HUDs hidden while a menu covers the game (FUN_00470770 states != 0: the message box 3, the
    // pause 4 and its pages; FUN_003f4198 / FUN_0016ba60 hide the player's HUD there): menu = the pause menu is open;
    // the message box counts by itself. The menu's own HUDs (PauseMenu, Prompt, Left / RightButton) stay
    void HudsUnderMenu(bool menu);
    bool Cinematic() const;
    bool CanSkipCinematic() const;
    // a movie plays over the level (the original's app movie state 12: no pause menu, no map; Circle skips it)
    bool MoviePlaying() const;
    CinematicResume CaptureCinematicSkip() const;
    // between the jobs (game/hub.h): no job, the player as `actor` at the spawn point (the hub after the hideout);
    // set before Start. onTrigger: each trigger the player enters (the hub's job markers, the hideout's door)
    void SetFreeRoam(const std::string& actor, const std::string& spawn);
    // (seat: the player who entered it, 0 player 1; the local split screen's others 1..3)
    void SetTriggerHandler(std::function<void(const std::string& trigger, int seat)> onTrigger);
    // (the local split screen) seat's character definition in this level ("" not in the world)
    std::string SeatCharacter(int seat) const;
    bool TriggerCentre(const std::string& trigger, float out[3]) const;
    const float* PlayerPosition() const;   // (null: no player yet)
    // the map's blips (FUN_00388070): the player's facing (radians, +z at 0) and the guards still up
    float PlayerYaw() const;
    std::vector<std::array<float, 3>> Foes() const;
    std::string GoalText() const;          // the running goal's Text, as the ticker shows it (the map's Status)
    const std::string& PlayerActor() const;
    // the multistate music's inputs (FUN_0044a990): the player sneaks (its entity flag +0xb8 & 8, the stealth
    // footstep's condition), a guard is after the player (the alert flag's AI input, [0xf557f0]+0x1c)
    void MusicInputs(bool* sneaking, bool* alerted) const;

    // ---- the local split screen (game/localcoop.h, docs/COOP.md "Sly 4"): this frame's views
    int Views() const;                            // 1: player 1 alone (a full-screen moment, nobody else in), else 2..4
    int ViewSeat(int view) const;                 // the view's player (0 player 1, 1..3 the others)
    const float* ViewPosition(int view) const;    // its character's feet (null none)
    float ViewHealth(int view) const;             // its health / max (0..1)
    std::string ViewCharacter(int view) const;    // its character's definition
    // the shared bar's counters: the episode's bottles and masks (false: none here)
    bool BarCounts(int* bottles, int* bottlesTotal, int* masks, int* masksTotal) const;
    // GameApp::Draw: the world's camera (its field of view for the view's aspect) and the character meter set for the
    // view's player before it is drawn; EndViews puts player 1's back after the last one
    void BeginView(int view, float aspect, bool bar = false, bool showHud = true);   // bar: the shared bar shows the counters (not the view)
    void EndViews();
    // the world's camera now (world transform, fov): player 1's view (the markers' projection in view 0)
    bool ViewCamera(int view, float m16[16], float* fovY) const;

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
