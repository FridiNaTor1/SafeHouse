#pragma once
// The game layer of the boot: the Game object (0xe97060), its GameApp (vtable 0x8e29b0), the main loop's per-frame
// functions, the loading screen, and the progression data GameApp::Init loads (upgrades, awards, episodes, the
// license, save data, trophies). Addresses: notes/ENGINE.md.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../ape/xmb.h"

namespace ape { struct ApeLevel; }
namespace gui { struct MenuNav; }

namespace game {

// ---------------------------------------------------------------- progression data
struct Upgrade {                 // Scripts/Upgrades.xmb <Upgrade> (0x98-byte records at 0xeb64ec; at most 0x53)
    uint32_t id = 0, abilityId = 0, type = 0, jobHash = 0;
    int32_t cost = 0;
    std::string titleId, descId;
    bool flag = false;           // (h_c5e921c2)
};
struct Award {                   // Scripts/Awards.xmb <Award Name Number grade>
    uint32_t name = 0, grade = 0;
    int32_t number = -1;
};
struct Episode {                 // Scripts/Episodes.xmb <Episode File GameFlow>
    std::string file;
    int32_t gameFlow = 0;
    std::unique_ptr<ape::XmbDoc> xml;
};
std::vector<Upgrade>& Upgrades();
std::vector<Award>& Awards();
bool Upgrades_Load(const char* path);   // FUN_0036a840
bool Awards_Load(const char* path);     // FUN_0007e1d0

// License_CheckFullVersion 0x2c7bc8: the full game (the K license content "UP9000-NPUA80882_00-KBENTLEYSH000001") or
// the trial. Here: the install's manifest (the installer verified the user's .rap)
bool License_CheckFullVersion();
bool License_IsFull();

// save data (cellSaveData on the PS3: "save.dat" in the title's save folder) -> <user-dir>/Saves, like Sly 2's
std::filesystem::path SaveData_Root();     // Saves/
void SaveData_Init();                   // FUN_0007a680: the save icon (System/Save/ICON0.PNG)

// trophies (NPWR04194 on the PS3; the thread 0x3c52d8) -> our own achievements: a stub that records unlocks in
// <user-dir>/achievements.txt
void Achievements_Init();
void Achievements_Unlock(int awardNumber);   // -> ape::trophies::Unlock (the Hackpack only: not as Sly 4's guest)
void Trophies_Init();                        // the trophy store, popup and list (Game_Init; docs/TROPHIES.md)
std::string Trophies_Language();             // the game's language as a trophy pack language code

// ---------------------------------------------------------------- the loading screen (0x78410 / 0x78798)
// The original runs a thread ("Loading Screen") that draws MEM:LoadingScreenIcon.tga, pulsing, on black, at 60 Hz
// while the main thread loads. The tuning: Game.LoadingScreen.Enable / ZoomScale / ZoomSpeed.
// the pause screen's blur and tint (game/screenfx.cpp: FUN_00332c14 / FUN_0033287c, nested; ScreenFx_Update once a frame)
void ScreenFx_PauseOn();
// (another tint than Game.PauseScreen.DesatColor: Sly 4's arcade board, FUN_003f22f8, fades to white -- a grey picture;
// RPCS3 sc08peek: the entry's colour 0xffffffff with the pause screen's blur 0.9 and 0.5 s)
void ScreenFx_PauseOn(const uint8_t tint[4]);
void ScreenFx_PauseOff();
bool ScreenFx_PauseActive();
void ScreenFx_Update(float dt);
// a colour fade pushed on FUN_00337b38's stack (amount `from` -> `to` over `duration`, the tint white -> `tint`); drawn
// while it is the top one; ScreenFx_FadesClear empties the stack (a level change)
void ScreenFx_Fade(float from, float to, float duration, const uint8_t tint[4]);
void ScreenFx_FadesClear();
// the loading screen between two levels (game/levelwipe.cpp, notes/GUI.md "The LevelWipe"): the current level's
// "LevelWipe" HUD comes in with a hint and the counters, `load` loads the next level once it covers the screen, the
// new level's "LevelWipe" holds at its outro's first frame, then its outro reveals the level (`revealed` at the outro's
// start: the level's menu comes in under it). False: a wipe already runs. Until the outro is over the input waits.
// restart: the level restarts behind it (GameApp's FUN_0028d46c: no hint, the outro at once after the intro)
// (`hud`: another wipe HUD of the level when it has one -- GameApp's restart after a loss shows "DeathWipe")
bool LevelWipe_Start(std::function<bool()> load, std::function<void()> revealed = {}, bool restart = false, const char* hud = nullptr);
bool LevelWipe_Active();
void LevelWipe_Hurry();   // (the debug menu's warps: the running wipe does not hold for the original's load time)
bool LevelWipe_Covered();
void LevelWipe_Update(float dt);
void LevelWipe_DrawLoadingIcon();
void LoadingScreen_Begin(bool withIcon);
void LoadingScreen_End();
bool LoadingScreen_Active();
bool LoadingScreen_HasIcon();
void LoadingScreen_DrawIcon(double elapsed);

// ---------------------------------------------------------------- GameApp and Game
class GameApp {                 // vtable 0x8e29b0
public:
    GameApp();                  // FUN_00329b38 (the episodes)
    virtual ~GameApp() = default;
    virtual void Init();        // vf08 0x336c14
    virtual void Update(float dt);   // vf10 0x338b20
    virtual int State(int level);    // vf20 0x33a35c: the state at a level (level 0: 0 front end, 1 game, 4 quit)

    // the app's state machine (vf24 0x35fda8 runs it): four levels of states, each set by FUN_00335a08 (setting a
    // level clears the deeper ones), each with the time spent in it (the timer at this+0xc)
    int states[4] = {0, 0, 0, 0};
    float stateTime[4] = {0, 0, 0, 0};
    void SetState(int level, int state);   // FUN_00335a08 (traced as GameApp_SetState)

    std::vector<Episode> episodes;
    uint32_t pendingLevel = 0;  // +0x128718: the level the app switches to (FUN_003363ac)
    void RequestLevel(uint32_t levelHash, bool flag);   // FUN_003363ac
};

struct Game {                   // 0xe97060
    GameApp* app = nullptr;     // +0
    float frameTime = 1.0f / 60.0f;   // +0xa4 (0x3c888889)
    bool keepTuningStrings = false;   // +10
    uint32_t frame = 0;
};
Game& TheGame();

bool Game_Init(Game& g);              // 0x32f92c
int Game_RunFrame(Game& g);           // FUN_00328668: the app's frame, returns the app state
void Game_Update(Game& g, int mode);  // 0x326118
void Game_Shutdown(Game& g, int how); // 0x325f6c
void Game_Draw(Game& g);              // what the frame shows (until the renderer: the GUI's screen, else black)

// the front end (game/frontend.cpp): GameApp vf24's states for the front end (the settings check, the language menu,
// the legal screens, the title, the main menu, new game / load, the start of the game in the FrontEnd level: the
// street and the arcade), its drawing, and the language
void FrontEnd_Update(GameApp& app, float dt);   // the update message of vf24 (one frame)
bool FrontEnd_CanPause(GameApp& app);
void FrontEnd_Draw(GameApp& app);
bool FrontEnd_DrawsWorld(GameApp& app);   // false on the 2D-only screens (the legal screens)
// the world's frame into the window (world/world_game.cpp: the 3D level and its post chain; the GUI goes over it);
// false when no world is loaded (or the build has no render layer)
bool World_Draw(int pictureWidth, int pictureHeight);
void World_Unload();                 // the world's level (its GPU objects) gone, at the shutdown
void World_Dump(const char* path);   // BENTLEY_WORLD_DUMP=FILE: the world's entities and camera at the end of the run
// the FrontEnd level's mechanic (world/world_game.cpp; C8e1b48): the world, the vignette and indoor entities, the
// camera's broadcasts (SetOutsideCamera, TransitionInsideCamera, SetLocation, HideAllEntities), the cabinets
struct LevelXmb;
void FrontEndMechanic_Start(const ape::ApeLevel& level, const std::vector<LevelXmb>& xmbs);
// a level's sound banks (its SBKH / SBKD resources: SFX, VO, ambience) into the SoundMgr; the count (game/director.cpp)
int Level_LoadSoundBanks(const ape::ApeLevel& level);
bool FrontEndMechanic_Broadcast(const std::string& event, const ape::XmbNode& action);
void FrontEndMechanic_Update(GameApp& app, float dt, uint32_t pressed);
// back from a minigame: the arcade inside, the players at the cabinets, the camera at the cabinet's view
void FrontEndMechanic_ResumeAtCabinet(const std::string& arcade, bool zoomed = false);
// game/frontend.cpp: the FrontEnd level's directors, world and HUD again; grid: at the cabinet's zoom, its game menu up
void FrontEnd_Resume(GameApp& app, const std::string& arcade = "SystemCracker", bool grid = false);
// the debug menu's warps (game/debugmenu.cpp; no minigame running): the FrontEnd level again as FrontEnd_Resume, then
// the control script in `state` (a hub location: "Outside", "GeneralViewLoop", "SystemCrackerZoom" ...), the camera
// at the clip's end (speed > 0) or start (< 0), the mechanic's location ("outsideStart" / "insideStart" /
// "basementStart"); DebugTitle: the same reload, then the title (as after the legal screens)
void FrontEnd_DebugWarp(GameApp& app, const std::string& state, const std::string& clip, float speed, const std::string& location);
void FrontEnd_DebugTitle(GameApp& app);
void FrontEndMechanic_DebugWarp(const std::string& location, const std::string& clip, float speed);   // (world/world_game.cpp)
// the Options pages (game/frontend.cpp): the main menu's and the minigames' pause menu's (page 1: Game). Update runs
// the page on the HUD menu `hud` (its state switched to the page's) and returns true once Back left it (saved)
void Options_Open(int page = 1);
void menuPageSounds();               // a menu page change: .TurnPage + .PauseMenu_Select (GameApp::vf24)
void promptSound(bool accept);       // the Prompt HUD's × (.Confirm) / ○ (.PauseMenu_Back)
bool Options_Update(const char* hud, gui::MenuNav& nav, std::string& navFrame, float dt, uint32_t pressed, uint32_t held);
// the minigames' pause menu (game/pausemenu.cpp): the level's "PauseMenu" HUD menu over the pause blur (FUN_00332df0's
// HUD state 4): Restart / Options / Challenges / Exit (the original's More Sly row, the PSN store ad, removed). Challenges
// (Progress: HUD state 11, FUN_002cea48) shows the stage's ChallengePause HUD with these texts and won rows.
// A minigame: PauseMenu_Open(its challenges) on START, PauseMenu_Update each frame while paused (Resume / Restart /
// Exit: PauseMenu_Close, then its own), e.g. game/sparkrunner.cpp's Mode::Pause
enum class PauseAction { None, Resume, Restart, Exit, Load };
struct PauseChallenges {
    std::string tag;                  // the arcade's art in the ChallengeMenu prefab: "SC", "SR", "AE"
    std::vector<std::string> texts;   // the stage's challenges (up to five)
    uint8_t bits = 0;                 // the rows won (the save's record)
    std::vector<float> progress;      // each row's progress in this run, 0..1 (FUN_002bf128; shown "%d %%"; none: 0 %)
};
namespace arcade { class Arcade; }
PauseChallenges PauseMenu_Challenges(const arcade::Arcade& a, int game, const std::string& tag);
enum class PauseScope { Stage, Hub };
void PauseMenu_Open(const PauseChallenges& challenges = {}, PauseScope scope = PauseScope::Stage);
void PauseMenu_Close(bool restoreHuds = true);
enum class PauseLoadAction { Stay, Back, Loaded };
bool PauseLoad_Open();
void PauseLoad_Close();
PauseLoadAction PauseLoad_Update(float dt, uint32_t pressed, uint32_t held);
bool PauseMenu_IsOpen();
PauseAction PauseMenu_Update(float dt, uint32_t pressed, uint32_t held);
// the cabinet's game menu in the FrontEnd level (game/cabinetgrid.cpp): the GameMenu HUD dressed with the arcade's grid;
// Update returns the cell × plays (an open stage), else -1
// The GameMenu HUD is used in the cabinet and by the grid after a stage.
int ArcadeGrid_Mouse(int cursor, int count, uint32_t& pressed);
void ArcadeGridHud_Begin(const std::string& tag, int tokens);
void ArcadeGridHud_Update(const arcade::Arcade& data, const std::string& tag, int cursor, float dt);
bool CabinetGrid_Open(const std::string& arcade);
void CabinetGrid_Close(bool keepFaces = false);   // keepFaces: the grid stays dressed (under the LevelWipe)
bool CabinetGrid_IsOpen();
bool CabinetGrid_ShowScores();
bool CabinetGrid_ScoresOpen();
void CabinetGrid_HideScores();
void CabinetGrid_DrawScores();
int CabinetGrid_Cursor(const std::string& arcade);
int CabinetGrid_Update(float dt, uint32_t pressed);
// the game's language (DAT_00ebd6c8, the index into the table at 0x8adc0c): from Settings.ini, else the PC's
struct Language {
    int index = 0;              // the game's index (0 English, 1 French, ... 16 EnglishUk, 17 PortugueseBr)
    const char* strings = "English";   // GUI/Strings_<strings>.str
};
const Language& Language_Get();
std::vector<std::pair<std::string, std::string>> Language_Options();
void Language_Apply(const std::string& setting);
void Language_Init();

// FUN_002455d0: the front end's start (the hub/front-end manager 0xcdebd4): the FrontEnd level's definition and its
// GUI scene (Scripts/UI/FrontEnd.xml: the legal screens' textures)
void FrontEnd_Init();
}  // namespace game
namespace ape { struct ApeLevel; }
namespace game {
ape::ApeLevel& FrontEnd_Level();

} // namespace game
