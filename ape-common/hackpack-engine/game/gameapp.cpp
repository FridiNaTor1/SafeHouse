// Game (0xe97060) and GameApp (vtable 0x8e29b0): Game_Init, GameApp's constructor and Init, the per-frame functions.
#include "perfzones.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "../../agl/render2d.h"
#include "../ape/core.h"
#include "../ape/leveldef.h"
#include "../ape/tune.h"
#include "../middleware/sound.h"
#include "game.h"
#include "director.h"
#include "touch.h"
#include "gui.h"
#include "../ui/gui_widget.h"
#include "alterego.h"
#include "../ui/gui_render.h"
#include "sparkrunner.h"
#include "systemcracker.h"
#include "cloud.h"
#include "debugmenu.h"
#include "speedrun.h"
#include "trophies/trophies.h"
#include "display.h"

namespace game {

namespace {
ape::TuneRef s_levelName("Game.LevelName");
ape::TuneRef s_jobName("Game.JobName");
ape::TuneRef s_gameType("Game.Type");
} // namespace

Game& TheGame() {
    static Game g;
    return g;
}

// ---------------------------------------------------------------- GameApp
// FUN_00329b38 (2,092 lines: the split-screen render views "SplitRender%d", the HUD ...). What the boot reads in it:
// the episode list, Scripts/Episodes.xml, and each episode's file.
GameApp::GameApp() {
    ape::XmbDoc doc("Scripts/Episodes.xml");
    if (!doc.Load()) return;
    const ape::XmbNode master = doc.FindRoot("MasterEpisodes");
    for (ape::XmbNode e = master ? master.FirstChild("Episode") : ape::XmbNode(); e; e = e.NextSibling("Episode")) {
        Episode ep;
        if (const char* f = e.GetString("File")) ep.file = f;
        e.GetInt(ape::HashName("GameFlow"), &ep.gameFlow, 0);
        ep.xml = std::make_unique<ape::XmbDoc>(ep.file);
        ep.xml->Load();
        episodes.push_back(std::move(ep));
    }
}

// GameApp::Init 0x336c14 (vf08)
void GameApp::Init() {
    ape::TraceCall("GameApp::Init");
    License_CheckFullVersion();   // after FUN_002c2ad4 (the trial's state)
    // FUN_002c224c: a PSN check; else the trophy thread (NPWR04194) -> our achievements
    Achievements_Init();
    // FUN_00336798: the strings, GUI_Common and its scene, in the game's language (the PS3's system language there;
    // Settings.ini's [Language] here, Auto = the PC's: Language_Init)
    Language_Init();
    gui::GuiSys_LoadCommon(Language_Get().strings);
    // "Common.Fade": a GUI node of GUI_Common, hidden (vf58(0)) until a fade runs
    SaveData_Init();              // FUN_0007a680
    Upgrades_Load("Scripts/Upgrades.xml");
    Awards_Load("Scripts/Awards.xml");
    ape::ApeLevelDef_LoadLevelList("Scripts/Sly4HackPackLevels.xml");
    // every level's Levels.xml, in the level tree's (hash) order, except the developers' test levels ("Dev/")
    for (size_t i = 0, n = ape::ApeLevelDef_Count(); i < n; ++i) {
        ape::ApeLevelDef* def = ape::ApeLevelDef_At(i);
        if (def && def->path.compare(0, 4, "Dev/") != 0) ape::ApeLevelDef_LoadLevelXml(*def);
    }
    snd::SoundMgr_Init("English");   // SoundMgr::GetLanguageFolderName(0) 0x3169f0
    // the HUD menus' cursor moves (GameApp's sound slot +0x128bd4: .PauseMenu_Scroll, played by FUN_00346770 on the GUI's
    // cursor event): the main menu, its Options pages, the minigames' pause menu
    gui::MenuNav::moveSound = [] { snd::SoundMgr_Play(".PauseMenu_Scroll"); };
    snd::SoundMgr_Pause(true);       // FUN_00319c30(1)
    FrontEnd_Init();                 // FUN_002455d0(0xcdebd4)
    // the start: a level from the command line or Game.LevelName (empty in the shipped Tuning.xml), a job
    // (Game.JobName), else the front end that FrontEnd_Init started
    const uint32_t level = ape::HashName(s_levelName->s);
    if (s_jobName->h == 0 && level != 0) RequestLevel(level, false);
    (void)s_gameType;
}

// FUN_003363ac: the level the app loads next (the level switch itself runs in Update, vf10)
void GameApp::RequestLevel(uint32_t levelHash, bool) {
    if (levelHash) pendingLevel = levelHash;
}

// GameApp vf10 0x338b20 (580 lines: the level switch, save/load, the cursors, the controller-lost message, the HUD).
// Ported: the update of the app's state machine (vf24 with the update message) for the front end and the start of
// the game in the FrontEnd level (game/frontend.cpp); the level switch, the cursors and the in-game HUD come with the
// minigames.
void GameApp::Update(float dt) {
    for (float& t : stateTime) t += dt;
    FrontEnd_Update(*this, dt);
}

int GameApp::State(int level) { return level >= 0 && level < 4 ? states[level] : 0; }

// FUN_00335a08
void GameApp::SetState(int level, int state) {
    if (level < 0 || level > 3) return;
    ape::TraceCall("GameApp_SetState", "%d %d @%d", level, state, ape::Frame());
    states[level] = state;
    stateTime[level] = 0;
    for (int l = level + 1; l < 4; ++l) states[l] = 0, stateTime[l] = 0;
}

// ---------------------------------------------------------------- the front end (FUN_002455d0)
namespace {
ape::ApeLevel g_frontEndLevel;   // the front end's level (Levels/UI/FrontEnd: Bentley's Arcade), loaded behind the screens
}
ape::ApeLevel& FrontEnd_Level() { return g_frontEndLevel; }

void FrontEnd_Init() {
    ape::ApeLevelDef* fe = ape::ApeLevelDef_Find(ape::HashName("FrontEnd"));
    if (fe) ape::ApeLevelDef_LoadLevelXml(*fe);
    gui::GuiSys_LoadScene("FrontEnd");
    // (the minigames' HUD texts: InGame.3DElements: the ChallengeMenu, the HighScore board, the Timer ...)
    gui::GuiSys_LoadScene("InGame");
    if (gui::Widget* root = gui::Gui_Find("InGame"))   // (only its 3D elements: the rest is the Sly 4 game's HUD)
        for (auto& c : root->children)
            if (c->name != "3DElements") c->visible = false;
    if (fe) ape::ApeLevel_Load(*fe, g_frontEndLevel);
}

// ---------------------------------------------------------------- Game
// Game_Init 0x32f92c
bool Game_Init(Game& g) {
    ape::TraceCall("Game_Init");
    g.frameTime = 1.0f / 60.0f;   // 0x3c888889
    // FUN_0039db5c(0): the GUI system; the two cursors "Common.Cursors.%02d" (GUI_Common is not loaded yet: none)
    ape::Tuning_LoadXml("Scripts/Tuning.xml", g.keepTuningStrings);
    g.app = new GameApp();   // FUN_00329b38
    g.app->Init();           // vf08
    DebugMenu_Init();        // (the PC debug menu: only with Debug mode on, notes/DEBUG.md)
    speedrun::Init(ape::Config().userDir);   // (ShadowNet speedrunner mode from the launcher, game/speedrun.h)
    Trophies_Init();         // (the PS3's trophies: ape-common/trophies, docs/TROPHIES.md)
    cloud::HandInWaitingScores();
    touch::Init();           // (touch play: the on-screen controls, game/touch.h)
    // FUN_00419010(0xe000): the job heap; sceNpManagerRegisterCallback: no PSN here
    return true;
}

// FUN_00328668: the app's frame. Returns the app state for main's loop.
int Game_RunFrame(Game& g) {
    ape::AppState_Set(ape::App_Running);
    ape::SysUtil_CheckCallback();
    ape::SysUtil_Continue();
    const float dt = ape::Clock_FrameDt();
    if (DebugMenu_On()) DebugMenu_Frame(*g.app, dt);   // (the debug menu, its warps and tools: Debug mode only)
    if (ape::AppState_Get() == ape::App_SystemMenu) {
        g.app->Update(0.0f);
    } else if (DebugMenu_WorldPaused()) {
        // (the debug menu open, or F8's frozen time: no update at all; the picture keeps drawing)
    } else if (ape::AppState_Get() != ape::App_Exit) {
        g.app->Update(dt * DebugMenu_TimeScale());   // vf10 (the debug menu's speed: 1 without Debug mode)
        if (g.app->State(0) == 4) ape::AppState_Set(ape::App_Exit);   // vf20
    }
    snd::SoundMgr_Update(dt);                  // FUN_003193e8
    speedrun::Frame(dt);
    ape::trophies::Frame(dt);
    ++g.frame;
    ape::Frame_Advance();
    return ape::AppState_Get();
}

// Game_Update 0x326118 (mode 2: both halves). The per-frame resets of the render / effect / UI systems
// (FUN_002fa3b0, FUN_002f87bc, FUN_00476abc, FUN_0008db68, FUN_00259434) and the deferred calls queue: none of those
// systems exists yet.
void Game_Update(Game&, int mode) { ape::TraceCall("Game_Update", "%d", mode); }

// what the frame shows: the renderer draws the GUI scenes when it lands; until then black (the original's first
// frames after the loading screen are the FrontEnd scene fading in its first legal screen)
void Game_Draw(Game& g) {
    static const uint8_t black[4] = {0, 0, 0, 255};
    // the world (the level the game is in: Bentley's Arcade, a minigame) behind the GUI, unless the screen is 2D only
    // (the legal screens)
    int fw = 1280, fh = 720;
    if (GLFWwindow* window = ape::ApeCore_Window()) glfwGetFramebufferSize(window, &fw, &fh);
    const display::Size picture = display::PictureSize(fw, fh);
    const bool drawsWorld = g.app && FrontEnd_DrawsWorld(*g.app);
    if (drawsWorld) sr::QueueTrail();
    const bool world = drawsWorld && World_Draw(picture.width, picture.height);
    // The 2D HUD shares the picture's viewport. Legal screens keep their centered 16:9 canvas.
    float sx = 1, sy = 1;
    if (world) {
        const float aspect = float(picture.width) / picture.height, wide = 16.0f / 9.0f;
        sx = std::max(1.0f, aspect / wide), sy = std::max(1.0f, wide / aspect);
    }
    gui::SetScreenScale(sx, sy);
    r2d::SetSpaceScale(sx, sy);
    r2d::BeginFrame(world ? picture.width : 0, world ? picture.height : 0);
    if (!world) r2d::Clear(black);
    if (g.app && !DebugMenu_HudHidden()) {
        ape::perf::Scope zone(ape::perf::Hud2D);
        FrontEnd_Draw(*g.app);
        if (world) LevelWipe_DrawLoadingIcon();
    }
    if (!DebugMenu_HudHidden()) touch::Draw();   // (the touch controls over the GUI; nothing unless touch is the input)
    ape::trophies::List_Draw();   // (the main menu's Trophies page and the unlock popup over the game)
    ape::trophies::DrawPopup();
    if (DebugMenu_On()) DebugMenu_Draw();
    speedrun::Draw();
}

#if !BENTLEY_AGL
bool World_Draw(int, int) { return false; }
void World_Dump(const char*) {}
void World_Unload() {}
#endif

void Game_Shutdown(Game& g, int) {
    ape::trophies::Shutdown();
    if (const char* p = std::getenv("BENTLEY_WORLD_DUMP")) World_Dump(p);
    if (const char* p = std::getenv("BENTLEY_SC_DUMP")) sc::Dump(p);
    if (const char* p = std::getenv("BENTLEY_AE_DUMP")) ae::Dump(p);
    if (const char* p = std::getenv("BENTLEY_SR_DUMP")) sr::Dump(p);
    snd::SoundMgr_Shutdown();
    // The HUD can own a separate scene, so release it before the renderer closes.
    Hud_Clear();
    delete g.app;
    g.app = nullptr;
    // the world's GPU objects go while the renderer is still up (a static World's destructor ran after it: a crash
    // at exit on OpenGL, and on Vulkan with the depth texture)
    World_Unload();
}

} // namespace game
