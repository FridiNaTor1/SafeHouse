#pragma once
// The game layer: the command-line configuration, GameApp (the original's app object and its state machine) and the
// pieces it runs: the startup cards and movie (startup.cpp), the front end (frontend.cpp) and the levels (level.cpp).
//
// GameApp's phases are the retail GameApp state byte ([[0x00f65ca0] + 0x8] + 1 in the US executable; the RPCS3 routes
// in tools/rpcs3-*.json wait on it): 5 the startup cards, 6 the Sanzaru movie, 7 the title, 8 the main menu, 10 the
// New Game save step, 13 Options, 16-19 its pages, 28 the story prompt, 0 / 1 loading a level, 2 in the level.

#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

struct GLFWwindow;
namespace ape { struct PadState; }
namespace gui { class StringTable; }

namespace cane::sly4 {

class Assets;

class GameOptions;
class LevelSession;
class Tuning;
class Job;

// main.cpp's command line (Bentley-Release's conventions)
struct Config {
    bool headless = false;      // --headless / SLY4_HEADLESS=1: GLFW's null platform, lavapipe, fixed steps, PNG shots
    bool hidden = false;        // --hidden: no visible window
    bool fixedStep = false;     // --fixed-step: 1/60 s per frame, unpaced (comparisons)
    bool skipIntro = false;     // --skip-intro: no startup cards / movie
    int width = 1280, height = 720;   // --size WxH (2560x720 is 32:9)
    int frames = 0;             // --frames N: quit after N frames (0: until the window closes)
    std::string input;          // --input SPEC: scripted pad ("start@120,down@200,cross@260+6")
    std::vector<std::pair<int, std::string>> shots;   // --shots LABEL@FRAME,...
    std::filesystem::path shotDir = ".";              // --shot-dir
    std::filesystem::path trace;                      // --trace FILE: a line per GameApp event
    std::filesystem::path dumpPrefix;                 // --dump-render PREFIX@FRAME: the renderer's JSON dumps
    int dumpFrame = -1;
    std::string level;          // --level PATH: straight into a level (registry path, "Paris/Streets")
    std::string job;            // --job ID: the job to run there (default: the new game's, Paris_Prologue; "none")
    std::string goal;           // --goal NAME: start the job at that goal (developers)
    std::string dumpXmb;        // --dump-xmb MEMBER (developers)
    std::string dumpCooked;     // --dump-cooked MEMBER (developers)
    std::string listMembers;    // --list-members TEXT (developers)
    bool listing = false;
};

enum class Phase : int {
    Unload = 0, LoadLevel = 1, InLevel = 2, StartupCards = 5, StartupMovie = 6, Title = 7, MainMenu = 8, NewGame = 10,
    Options = 13, OptionsGame = 16, OptionsControls = 17, OptionsAudio = 18, OptionsHelp = 19, Story = 28,
};

class GameApp {
public:
    GameApp(const Config& config, const Assets& archive, const std::filesystem::path& root,
            const nlohmann::json& manifest, GLFWwindow* window);
    ~GameApp();

    void Init();
    // one frame of the game; false: quit (the window closed or the game asked)
    // pad2: player 2's pad while a 2-player minigame runs and seat 2 has a device (GameInput::Player2)
    bool Update(float dt, const ape::PadState& pad, const ape::PadState* pad2 = nullptr);
    // the players the game wants now: the hacking minigame's level's players (2 in System Cracker09Multi and Alter
    // Ego06 / 07 Multi), else 1 (main.cpp seats a second device for 2: GameInput::SetPlayers)
    int Players() const;
    void Draw(int width, int height);
    void Shutdown();

    Phase CurrentPhase() const { return m_phase; }
    void SetPhase(Phase phase);   // (traced as "phase N" like the RPCS3 routes' state waits)
    int Frame() const { return m_frame; }
    void Trace(const char* fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 2, 3)))
#endif
        ;
    uint32_t PlaySound(const char* name, float volume = 1, uint32_t group = 0, int priority = 0);

    const Config& Cfg() const { return m_config; }
    const Assets& Archive() const { return m_archive; }
    const std::filesystem::path& Root() const { return m_root; }
    const nlohmann::json& Manifest() const { return m_manifest; }
    GLFWwindow* Window() const { return m_window; }
    float TuneFloat(const char* key) const;
    const Tuning& GameTuning() const;
    std::array<float, 3> TuneVec3(const char* key) const;
    bool TuneHas(const char* key) const;
    const gui::StringTable& Strings() const;
    GameOptions& Options();

    // the front end asks for a level (New Game) or the end of the game
    // job: "" the level's usual one (--job / --goal, else the new game's there); "default" the new game's there; an
    // Episode*.xmb <Job iD>; "none" no job (the debug menu's warps)
    // goal: start the job at that goal (a loaded save's resume point, game/progress.h; a mission's return)
    void RequestLevel(const std::string& registryPath, const std::string& job = {}, const std::string& goal = {});
    bool RequestCinematicSkip();
    // the job-fail screen's Try Again: the original's JobFailScreen (vtable 0xb1f910, update FUN_0036f438) runs
    // the DeathWipe (DAT_00f64cf0 = "DeathWipe") in and, covered, FUN_0048972c -> GameApp state 6: the level reset (its
    // entities, guards, spawners, goals FUN_002dddcc) at the goal again, PlayOnce scripts kept; then the wipe's outro
    bool RequestCheckpointRetry();
    // back to the front end at the title (the debug menu's warp; the FrontEnd level reloaded, no startup cards), or
    // (loadGame) on its Load Game page (the pause menu's Load Game)
    void RequestFrontend(bool loadGame = false);
    // between the jobs: a level with no job, the player as `actor` (the hideout's exit into the episode's hub)
    // spawnPoint: the teleporter's DestLevelSpawnPoint (GameApp +0x128160), "" the hub's default spawn
    void RequestFreeRoam(const std::string& registryPath, const std::string& actor, const std::string& spawnPoint = {});
    // (any character in any level, game/actors.h) the actors every level loads from now on, copied in from
    // another level when it does not have them (the debug menu's Characters, co-op later)
    void WantActor(const std::string& actor);
    // the next level change shows the loading screen (game/loading.h: the hideout's exits, the hub's way back)
    void RequestLoadingScreen();
    // this frame's 3D picture (the scene, before the GUI) once drawn, RGB top row first: the binocucom's
    // polaroid (the original renders the view into it)
    // seat: whose view (the local split screen: that player's view alone, cut out of the window)
    void RequestScenePicture(std::function<void(int width, int height, const std::string& rgb)> done, int seat = 0);
    const std::vector<std::string>& WantedActors() const;
    // the split screen's characters the level being loaded brings in: the seats' choices and the preload
    // policy's (coop::PreloadPolicy); empty with one player
    const std::vector<std::string>& CoopActors() const;
    // the debug menu's swap to an actor the loaded level does not have: the level again (the job from its last checkpoint
    // goal, else the goal running now; the hub as that actor) with the actor copied in, then the player is `actor`
    // where it stood (Job::Start takes it with TakeActorSwap)
    bool ReloadWithActor(const std::string& actor, const float* position, float yaw, const std::string& goalNow = {});
    bool TakeActorSwap(std::string* actor, float position[3], float* yaw);
    // the level loaded now: the game's, else the front end's (null during the startup's first frames)
    LevelSession* CurrentLevel();
    // a job's hacking mission (its run of goals whose AssociatedLevel is a minigame level: "System Cracker01"): the
    // minigames on the Hackpack's shared engine (ape-common/minigames/hackpack_guest.h) with the job's goals
    // (goalsPath from firstGoal); when it is won the job goes on at the goal after the run (or the one its scripts asked
    // for) in that goal's level, else returnPath at resumeGoal; left: returnPath at the hacking goal again
    // (notes/PROGRESS.md, ""). An arcade level uses the transition from its LevelParams.
    struct MissionRequest {
        std::string level, goalsPath, firstGoal;   // the minigame level, the job's goals, the run's first goal
        std::string returnPath, job, resumeGoal;   // where the job goes on
        // (the local split screen) the player who used the console (0 player 1): it plays the mission's first slot,
        // a second slot (the 2-player minigames) goes to the next player in seat order
        int seat = 0;
    };
    void RequestMission(const MissionRequest& request);
    bool InMission() const;
    void RequestQuit() { m_quit = true; }
    // (the first mask's prompt, Yes: FUN_002e7694 -> GameApp state 0xd) the pause menu's Extras page next frame
    void RequestPauseExtras() { m_pauseExtras = true; }
    // New Game's story prompt: "Want the full story?" (the first level's prologue reads it)
    bool SetLanguage(const std::string& table);   // the GUI string table (game/pcsettings.h)
    void SetFullStory(bool full) { m_fullStory = full; }
    bool FullStory() const { return m_fullStory; }
    bool frontendGuiPrepared = false;   // (the front end's row changes to the GUI scenes, once per build)

    // ---- the save (game/progress.h, game/save.h; notes/SAVE.md)
    // the game was started from Load Game (the jobs' loadFromSave variable; New Game clears it)
    void SetLoadedFromSave(bool loaded) { m_loadedFromSave = loaded; }
    bool LoadedFromSave() const { return m_loadedFromSave; }
    // Load Game / Continue: the saved game's level, job and goal (false: nothing to start)
    bool ContinueTarget(std::string* level, std::string* job, std::string* goal) const;
    bool SaveFromPause();
    // the original's autosave points (GameApp+0x48: after a level with a job loads, at a checkpoint goal, a job done):
    // the save is written at the end of the frame, with the "saving" icon (HUD FX_AutoSave, at least Game.SaveTime)
    void RequestAutosave(const char* reason, bool now = false);   // now: the next frame, cutscene or not (debug menu)
    // from the level's game (game/job.cpp)
    void JobStarted(const std::string& job);
    // the job the loaded level runs ("" none: the front end, the hideout, the hub between jobs)
    const std::string& CurrentJobId() const;
    void GoalActivated(const std::string& goal, bool checkpoint);
    void JobDone(const std::string& job);

private:
    void installGui();
    void drawPicture(int width, int height);
    void drawViews(int views, int width, int height);   // (the local split screen's frame: game/localcoop.h)
    void startMission();
    void endMission(bool won, bool returnToTitle);
    void closeMission();
    std::string goalLevelPath(const std::string& goalsPath, const std::string& goal) const;
    struct Impl;
    std::unique_ptr<Impl> m;
    const Config& m_config;
    const Assets& m_archive;
    const std::filesystem::path& m_root;
    const nlohmann::json& m_manifest;
    GLFWwindow* m_window;
    Phase m_phase = Phase::StartupCards;
    int m_frame = 0;
    std::array<int, 4> m_region{};   // the picture's part of the window (x, y, w, h; w 0: all of it)
    bool m_quit = false;
    bool m_pauseExtras = false;
    bool m_fullStory = false;
    bool m_loadedFromSave = false;
    std::FILE* m_trace = nullptr;
};

}  // namespace cane::sly4
