#pragma once
// The Hackpack's engine as a guest in another Sanzaru game (Sly 4's hacking missions, notes/PROGRESS.md).
// Bentley's Hackpack and Sly 4 share the minigames' code and the engine layer it is written against: that layer
// (ape-common/hackpack-engine/) is the `hackpack-engine` library both executables link. The host game keeps its window, Agl
// session and audio; while a mission runs, the Hackpack's engine (its file system on the host's install, tuning, level
// definitions, GUI, HUDs, director, world) owns the frame. Interface only: no Hackpack types.
#include <cstdint>
#include <functional>
#include <array>
#include <string>
#include <vector>

struct GLFWwindow;
namespace ape { struct PadState; }

namespace hackpack::guest {

enum class PauseResult { Stay, Resume, Restart, MainMenu };

struct PauseMenu {
    std::function<void()> open;
    std::function<PauseResult(float dt, uint32_t held, uint32_t pressed)> update;
    std::function<void()> close;
};

struct Options {
    GLFWwindow* window = nullptr;  // the host's window (its Agl session is current)
    std::string dataDir;           // the host's install (the Hackpack's install format: installation.json + data/)
    std::string userDir;           // a folder for the engine's own files
    std::string levelList = "Scripts/Sly4Levels.xml";   // the install's level registry
    std::string language = "English";
    bool fixedStep = false;        // (tests) the host's fixed frame step
    std::function<void(const std::string&)> log;
    PauseMenu pause;
    // the host's local arcade high-score tables (Sly 4: the save's 64 boards, block 0x260; LevelParams ArcadeLevel picks
    // one): read board n's five rows (false: none), write them back after a name entry. Unset: no board is shown
    std::function<bool(int board, std::array<uint32_t, 5>& scores, std::array<std::string, 5>& names)> readBoard;
    std::function<void(int board, const std::array<uint32_t, 5>& scores, const std::array<std::string, 5>& names)> writeBoard;
};

// once per run, before the first mission: false (and why) when the install cannot be used
bool Begin(const Options& options, std::string* why);
bool Started();
const PauseMenu* ActivePauseMenu();

// the minigame's outcome
enum class Result { Running, Won, Quit, ReturnToTitle };

// a hacking mission: the host job's run of goals in minigame levels (System Cracker, Spark Runner, Alter Ego: the type
// from the level's name), played straight (no arcade, no challenges) on that minigame's mission mode, one part per
// level in the run (ape-common/minigames/minigame_mission.h). Ends after the last part's win (System Cracker / Alter
// Ego: the HACK COMPLETE freeze screen; Spark Runner: its win cutscene) or when a goal after the run is asked for.
struct Mission {
    std::string goalsPath;   // the job's goals ("Scripts/Levels/Japan/Jobs/Fishy/Goals.xml"); empty: see level
    std::string firstGoal;   // the run's first goal; empty: the first goal of `level` in goalsPath
    // without goalsPath: the level by its registry name ("Alter Ego06b"), with the goals of the job that plays it (its
    // own Goals.xml, else the first job of the install's MiniGames episode whose goals have it: Minigame_AlterEgo06)
    std::string level;
    std::string job;         // the host job ID, for authored restart or win transitions
};
bool StartMission(const Mission& mission);
// (the Paris mission's first form: StartMission with the level only)
bool StartSystemCracker(const std::string& levelName);
// one frame of the mission (dt seconds, the host's pad 1, and player 2's pad in a 2-player level: null when nobody has
// taken seat 2); the result when it ended this frame
Result Update(float dt, const ape::PadState& pad, const ape::PadState* pad2 = nullptr);
// the players of the level being played (its LevelParams <Player>s: 2 in System Cracker09Multi and Alter Ego06/07
// Multi; the host seats a second device while it is 2)
int Players();
// after Won: the job's goal the host goes on from (the first goal after the run, or the one a script asked for);
// empty: the run was the job's end
std::string NextGoal();
std::string CurrentCheckpointGoal();
struct ArcadeExit {
    bool scoring = false;
    std::string quitLevel;
    std::string nextJob;
};
ArcadeExit CurrentArcadeExit();
// the level being played ("" between parts)
std::string CurrentLevel();
// the mission's picture and HUD (the host ends the frame and presents)
void Draw(int width, int height);
// the mission's level and HUDs released (after a Won / Quit, or to abandon it); the host's own systems take over again
void End();
bool Active();
// developers (the host's route pilot): the System Cracker's view (game::sc::Pilot_View) while one is played: the ship,
// the stick's frame (right, screen up on the floor), the current goal's place, the enemies up
struct ScPilotView {
    bool playing = false, hasTarget = false;
    float ship[3]{}, right[3]{}, up[3]{}, target[3]{};
    std::vector<std::array<float, 3>> foes;
    std::function<bool(const float a[3], const float b[3])> clear;   // (no wall between a and b for the ship)
};
bool SystemCrackerView(ScPilotView& out);
// the host's debug readout during a mission (Sly 4's debug overlay, as its levels show theirs): the minigame, its level
// (registry name and definition path), the job's goal being played, the player (ship / ball / Bentley) and the camera
struct DebugInfo {
    std::string game;                 // "System Cracker", "Spark Runner", "Alter Ego"
    std::string level, path, mode;    // "System Cracker01", "MiniGames/SystemCracker01", "Play"
    std::string goal;                 // the job's goal the part is at ("Minigame: Destroy the Firewall")
    std::string player;               // the controllable's definition (associatedPlayer / associatedDef)
    bool hasPos = false;
    float pos[3]{};
    float health = -1, maxHealth = -1, timeLeft = -1;
    int score = 0;
    bool hasCamera = false;
    std::array<float, 16> camera{};   // the camera's world matrix (agl::Mat4's column-major m)
};
bool Debug(DebugInfo& out);

}  // namespace hackpack::guest
